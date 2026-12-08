#define SECURITY_WIN32
#include "NetHook.h"
#include <security.h>
#include <schannel.h>

#pragma comment(lib, "secur32.lib")

#define TLS_BUF 16384

struct TlsConn
{
    SOCKET s;
    CredHandle cred;
    CtxtHandle ctx;
    SecPkgContext_StreamSizes sizes;
    BOOL haveCred;
    BOOL haveCtx;
    BYTE* buffered;
    int bufLen;
    int bufCap;
};

static int SockSendAll(SOCKET s, const char* buf, int len)
{
    int sent = 0;
    while (sent < len)
    {
        int n = Real_send(s, buf + sent, len - sent, 0);
        if (n == SOCKET_ERROR)
        {
            int e = WSAGetLastError();
            if (e == WSAEWOULDBLOCK)
            {
                Sleep(1);
                continue;
            }
            return -1;
        }
        sent += n;
    }
    return sent;
}

static BOOL VerifyCert(TlsConn* t, const char* host)
{
    PCCERT_CONTEXT cert = NULL;
    if (QueryContextAttributesA(&t->ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &cert) != SEC_E_OK)
        return FALSE;

    wchar_t whost[256] = L"";
    MultiByteToWideChar(CP_ACP, 0, host, -1, whost, 256);

    BOOL ok = FALSE;
    CERT_CHAIN_PARA cp;
    memset(&cp, 0, sizeof(cp));
    cp.cbSize = sizeof(cp);

    PCCERT_CHAIN_CONTEXT chain = NULL;
    if (CertGetCertificateChain(NULL, cert, NULL, NULL, &cp, 0, NULL, &chain))
    {
        SSL_EXTRA_CERT_CHAIN_POLICY_PARA extra;
        memset(&extra, 0, sizeof(extra));
        extra.cbSize = sizeof(extra);
        extra.dwAuthType = AUTHTYPE_SERVER;
        extra.pwszServerName = whost;

        CERT_CHAIN_POLICY_PARA pp;
        memset(&pp, 0, sizeof(pp));
        pp.cbSize = sizeof(pp);
        pp.pvExtraPolicyPara = &extra;

        CERT_CHAIN_POLICY_STATUS ps;
        memset(&ps, 0, sizeof(ps));
        ps.cbSize = sizeof(ps);

        if (CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain, &pp, &ps))
            ok = (ps.dwError == 0);

        CertFreeCertificateChain(chain);
    }
    CertFreeCertificateContext(cert);
    return ok;
}

TlsConn* NH_TlsCreate(SOCKET s)
{
    TlsConn* t = (TlsConn*)calloc(1, sizeof(TlsConn));
    if (!t) return NULL;
    t->s = s;
    return t;
}

void NH_TlsFree(TlsConn* t)
{
    if (!t) return;
    if (t->haveCtx) DeleteSecurityContext(&t->ctx);
    if (t->haveCred) FreeCredentialsHandle(&t->cred);
    free(t->buffered);
    free(t);
}

BOOL NH_TlsHandshake(TlsConn* t, const char* host, BOOL insecure)
{
    SCHANNEL_CRED sc;
    memset(&sc, 0, sizeof(sc));
    sc.dwVersion = SCHANNEL_CRED_VERSION;
    sc.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION;

    TimeStamp ts;
    if (AcquireCredentialsHandleA(NULL, UNISP_NAME_A, SECPKG_CRED_OUTBOUND, NULL,
        &sc, NULL, NULL, &t->cred, &ts) != SEC_E_OK)
        return FALSE;
    t->haveCred = TRUE;

    DWORD flags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY |
        ISC_RET_EXTENDED_ERROR | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM |
        ISC_REQ_MANUAL_CRED_VALIDATION;

    BYTE inBuf[TLS_BUF];
    int inLen = 0;

    SecBuffer out;
    SecBufferDesc outDesc;
    DWORD attrs = 0;

    memset(&out, 0, sizeof(out));
    outDesc.cBuffers = 1;
    outDesc.pBuffers = &out;
    outDesc.ulVersion = SECBUFFER_VERSION;

    SECURITY_STATUS ss = InitializeSecurityContextA(&t->cred, NULL, (SEC_CHAR*)host, flags, 0,
        SECURITY_NATIVE_DREP, NULL, 0, &t->ctx, &outDesc, &attrs, NULL);
    t->haveCtx = TRUE;

    for (;;)
    {
        if (out.pvBuffer)
        {
            if (SockSendAll(t->s, (const char*)out.pvBuffer, (int)out.cbBuffer) < 0)
                return FALSE;
            FreeContextBuffer(out.pvBuffer);
            out.pvBuffer = NULL;
            out.cbBuffer = 0;
        }

        if (ss == SEC_E_OK) break;
        if (ss != SEC_I_CONTINUE_NEEDED && ss != SEC_E_INCOMPLETE_MESSAGE &&
            ss != SEC_I_INCOMPLETE_CREDENTIALS)
        {
            NH_Debug("ISC failed ss=0x%08X inLen=%d", (unsigned)ss, inLen);
            return FALSE;
        }

        if (inLen >= TLS_BUF) return FALSE;
        int n = Real_recv(t->s, (char*)inBuf + inLen, TLS_BUF - inLen, 0);
        if (n <= 0)
        {
            NH_Debug("TLS recv failed n=%d err=%d ss=0x%08X", n, WSAGetLastError(), (unsigned)ss);
            return FALSE;
        }
        inLen += n;
        NH_Debug("TLS got %d bytes (total %d), ISC next", n, inLen);

        SecBuffer in[2];
        memset(in, 0, sizeof(in));
        in[0].BufferType = SECBUFFER_TOKEN;
        in[0].pvBuffer = inBuf;
        in[0].cbBuffer = (unsigned long)inLen;
        in[1].BufferType = SECBUFFER_EMPTY;
        in[1].pvBuffer = NULL;
        in[1].cbBuffer = 0;

        SecBufferDesc inDesc;
        inDesc.ulVersion = SECBUFFER_VERSION;
        inDesc.cBuffers = 2;
        inDesc.pBuffers = in;

        memset(&out, 0, sizeof(out));
        out.BufferType = SECBUFFER_TOKEN;
        outDesc.cBuffers = 1;
        outDesc.pBuffers = &out;

        ss = InitializeSecurityContextA(&t->cred, &t->ctx, (SEC_CHAR*)host, flags, 0,
            SECURITY_NATIVE_DREP, &inDesc, 0, NULL, &outDesc, &attrs, NULL);

        if (ss == SEC_E_INCOMPLETE_MESSAGE)
        {
            inLen = (int)in[0].cbBuffer;
        }
        else if (in[1].BufferType == SECBUFFER_EXTRA)
        {
            int extra = (int)in[1].cbBuffer;
            if (extra > 0 && extra <= inLen)
            {
                memmove(inBuf, inBuf + (inLen - extra), extra);
                inLen = extra;
            }
            else inLen = 0;
        }
        else inLen = 0;
    }

    if (!insecure && !VerifyCert(t, host))
        return FALSE;

    if (QueryContextAttributesA(&t->ctx, SECPKG_ATTR_STREAM_SIZES, &t->sizes) != SEC_E_OK)
        return FALSE;

    if (inLen > 0)
    {
        t->buffered = (BYTE*)malloc(inLen);
        if (t->buffered)
        {
            memcpy(t->buffered, inBuf, inLen);
            t->bufLen = inLen;
            t->bufCap = inLen;
        }
    }
    return TRUE;
}

BOOL NH_TlsHasData(TlsConn* t)
{
    return t && t->bufLen > 0;
}

static BOOL EnsureCap(TlsConn* t, int need)
{
    if (t->bufCap >= need) return TRUE;
    int cap = need + TLS_BUF;
    BYTE* p = (BYTE*)realloc(t->buffered, cap);
    if (!p) return FALSE;
    t->buffered = p;
    t->bufCap = cap;
    return TRUE;
}

int NH_TlsRecv(TlsConn* t, char* out, int len)
{
    if (len <= 0) return 0;

    if (t->bufLen > 0)
    {
        int n = t->bufLen < len ? t->bufLen : len;
        memcpy(out, t->buffered, n);
        memmove(t->buffered, t->buffered + n, t->bufLen - n);
        t->bufLen -= n;
        return n;
    }

    for (;;)
    {
        if (!EnsureCap(t, TLS_BUF)) { WSASetLastError(WSAENOBUFS); return SOCKET_ERROR; }

        int n = Real_recv(t->s, (char*)t->buffered, t->bufCap, 0);
        if (n == 0) return 0;
        if (n < 0)
        {
            int e = WSAGetLastError();
            WSASetLastError(e);
            return SOCKET_ERROR;
        }
        t->bufLen = n;

        for (;;)
        {
            SecBuffer b[4];
            memset(b, 0, sizeof(b));
            b[0].BufferType = SECBUFFER_DATA;
            b[0].pvBuffer = t->buffered;
            b[0].cbBuffer = (unsigned long)t->bufLen;
            for (int i = 1; i < 4; i++) b[i].BufferType = SECBUFFER_EMPTY;

            SecBufferDesc d;
            d.ulVersion = SECBUFFER_VERSION;
            d.cBuffers = 4;
            d.pBuffers = b;

            SECURITY_STATUS ss = DecryptMessage(&t->ctx, &d, 0, NULL);

            if (ss == SEC_E_INCOMPLETE_MESSAGE)
            {
                int more = (int)Real_recv(t->s, (char*)t->buffered + t->bufLen, t->bufCap - t->bufLen, 0);
                if (more == 0) return 0;
                if (more < 0)
                {
                    int e = WSAGetLastError();
                    WSASetLastError(e);
                    return SOCKET_ERROR;
                }
                t->bufLen += more;
                continue;
            }
            if (ss == SEC_I_CONTEXT_EXPIRED) return 0;
            if (ss != SEC_E_OK)
            {
                WSASetLastError(WSAECONNRESET);
                return SOCKET_ERROR;
            }

            BYTE* data = NULL;
            int dataLen = 0;
            BYTE* extra = NULL;
            int extraLen = 0;
            for (int i = 0; i < 4; i++)
            {
                if (b[i].BufferType == SECBUFFER_DATA)
                {
                    data = (BYTE*)b[i].pvBuffer;
                    dataLen = (int)b[i].cbBuffer;
                }
                else if (b[i].BufferType == SECBUFFER_EXTRA)
                {
                    extra = (BYTE*)b[i].pvBuffer;
                    extraLen = (int)b[i].cbBuffer;
                }
            }

            if (data && dataLen > 0)
            {
                int take = dataLen < len ? dataLen : len;
                memcpy(out, data, take);
                int rest = dataLen - take;
                if (rest > 0)
                {
                    memmove(t->buffered, data + take, rest);
                    t->bufLen = rest;
                }
                else if (extra && extraLen > 0)
                {
                    memmove(t->buffered, extra, extraLen);
                    t->bufLen = extraLen;
                }
                else
                {
                    t->bufLen = 0;
                }
                return take;
            }

            if (extra && extraLen > 0)
            {
                memmove(t->buffered, extra, extraLen);
                t->bufLen = extraLen;
            }
            else t->bufLen = 0;
        }
    }
}

int NH_TlsSend(TlsConn* t, const char* buf, int len)
{
    int total = 0;
    int maxMsg = (int)t->sizes.cbMaximumMessage;

    while (total < len)
    {
        int chunk = len - total;
        if (chunk > maxMsg) chunk = maxMsg;

        int pkt = (int)t->sizes.cbHeader + chunk + (int)t->sizes.cbTrailer;
        BYTE* p = (BYTE*)malloc(pkt);
        if (!p) { WSASetLastError(WSAENOBUFS); return SOCKET_ERROR; }

        memcpy(p + t->sizes.cbHeader, buf + total, chunk);

        SecBuffer b[4];
        memset(b, 0, sizeof(b));
        b[0].BufferType = SECBUFFER_STREAM_HEADER;
        b[0].pvBuffer = p;
        b[0].cbBuffer = t->sizes.cbHeader;
        b[1].BufferType = SECBUFFER_DATA;
        b[1].pvBuffer = p + t->sizes.cbHeader;
        b[1].cbBuffer = (unsigned long)chunk;
        b[2].BufferType = SECBUFFER_STREAM_TRAILER;
        b[2].pvBuffer = p + t->sizes.cbHeader + chunk;
        b[2].cbBuffer = t->sizes.cbTrailer;
        b[3].BufferType = SECBUFFER_EMPTY;

        SecBufferDesc d;
        d.ulVersion = SECBUFFER_VERSION;
        d.cBuffers = 4;
        d.pBuffers = b;

        SECURITY_STATUS ss = EncryptMessage(&t->ctx, 0, &d, 0);
        if (ss != SEC_E_OK)
        {
            free(p);
            WSASetLastError(WSAECONNRESET);
            return SOCKET_ERROR;
        }

        if (SockSendAll(t->s, (const char*)p, pkt) < 0)
        {
            free(p);
            return SOCKET_ERROR;
        }
        free(p);
        total += chunk;
    }
    return total;
}



