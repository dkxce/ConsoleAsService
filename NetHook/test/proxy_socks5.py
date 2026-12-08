#!/usr/bin/env python3
# РўРµСЃС‚РѕРІС‹Р№ SOCKS5-РїСЂРѕРєСЃРё: TCP CONNECT + UDP ASSOCIATE + Р»РѕРіРёСЂРѕРІР°РЅРёРµ С†РµР»РµР№.
import socket, threading, time, os, sys

HOST = '127.0.0.1'
PORT = 1080
UDP_ECHO_PORT = 9999
LOG_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'proxy_socks5-log.txt')

def log(msg):
    line = '[%s] %s' % (time.strftime('%H:%M:%S'), msg)
    print(line, flush=True)
    with open(LOG_FILE, 'a', encoding='utf-8') as f:
        f.write(line + '\n')

def recv_exact(c, n):
    data = b''
    while len(data) < n:
        chunk = c.recv(n - len(data))
        if not chunk:
            return None
        data += chunk
    return data

def read_target(c, atyp):
    if atyp == 1:
        a = recv_exact(c, 4)
        return socket.inet_ntoa(a), 'ip', a
    if atyp == 3:
        ln = recv_exact(c, 1)[0]
        h = recv_exact(c, ln).decode('ascii', 'replace')
        return h, 'domain', b''
    if atyp == 4:
        a = recv_exact(c, 16)
        return socket.inet_ntop(socket.AF_INET6, a), 'ip6', a
    return None, None, None

def pump(src, dst, label='?'):
    first = True
    try:
        while True:
            b = src.recv(65536)
            if not b:
                break
            if first:
                log('fwd %s %d bytes' % (label, len(b)))
                first = False
            dst.sendall(b)
    except Exception:
        pass
    finally:
        try:
            dst.shutdown(socket.SHUT_WR)
        except Exception:
            pass

def udp_worker(client_udp, client_addr):
    try:
        while True:
            try:
                data, src = client_udp.recvfrom(65536)
            except Exception:
                break
            if len(data) < 10:
                continue
            if data[0] != 0 or data[1] != 0:
                continue
            frag = data[2]
            if frag != 0:
                continue
            atyp = data[3]
            off = 4
            if atyp == 1:
                host = socket.inet_ntoa(data[off:off+4]); off += 4
            elif atyp == 3:
                ln = data[off]; off += 1
                host = data[off:off+ln].decode('ascii', 'replace'); off += ln
            elif atyp == 4:
                host = socket.inet_ntop(socket.AF_INET6, data[off:off+16]); off += 16
            else:
                continue
            port = int.from_bytes(data[off:off+2], 'big'); off += 2
            payload = data[off:]
            log('UDP %s:%d (%d bytes)' % (host, port, len(payload)))
            try:
                up = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                up.settimeout(3)
                up.sendto(payload, (host, port))
                resp, _ = up.recvfrom(65535)
                up.close()
                hdr = bytes([0, 0, 0]) + bytes([1]) + socket.inet_aton(host) + port.to_bytes(2, 'big')
                client_udp.sendto(hdr + resp, src)
                log('UDP response %d bytes' % len(resp))
            except Exception as e:
                log('UDP forward error: %s' % e)
    finally:
        try:
            client_udp.close()
        except Exception:
            pass

def handle(conn, addr):
    ctrl_udp = None
    try:
        ident = recv_exact(conn, 2)
        if not ident or ident[0] != 5:
            conn.close(); return
        methods = recv_exact(conn, ident[1])
        if methods is None:
            conn.close(); return
        chosen = 0x02 if b'\x02' in methods else 0x00
        conn.sendall(bytes([5, chosen]))

        if chosen == 0x02:
            auth = recv_exact(conn, 2)
            if not auth or auth[0] != 1:
                conn.close(); return
            uname = recv_exact(conn, auth[1])
            plen = recv_exact(conn, 1)
            if uname is None or plen is None:
                conn.close(); return
            passw = recv_exact(conn, plen[0])
            conn.sendall(bytes([1, 0]))
            log('auth user=%r' % uname.decode('latin1'))

        req = recv_exact(conn, 4)
        if not req or req[0] != 5:
            conn.close(); return
        ver, cmd, rsv, atyp = req
        host, kind, raw = read_target(conn, atyp)
        if host is None:
            conn.sendall(bytes([5, 8, 0, 1, 0,0,0,0, 0,0])); conn.close(); return
        port_raw = recv_exact(conn, 2)
        port = int.from_bytes(port_raw, 'big')

        if cmd == 3:
            client_udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            client_udp.bind((HOST, 0))
            client_udp.settimeout(None)
            bnd_port = client_udp.getsockname()[1]
            conn.sendall(bytes([5, 0, 0, 1]) + socket.inet_aton(HOST) + bnd_port.to_bytes(2, 'big'))
            log('UDP ASSOCIATE relay=%s:%d client=%s' % (HOST, bnd_port, addr[0]))
            threading.Thread(target=udp_worker, args=(client_udp, None), daemon=True).start()
            ctrl_udp = client_udp
            try:
                while True:
                    b = conn.recv(1024)
                    if not b:
                        break
            except Exception:
                pass
            return

        log('CONNECT %s:%d (%s)' % (host, port, kind))
        try:
            up = socket.create_connection((host, port), timeout=10)
        except Exception as e:
            log('upstream fail: %s' % e)
            conn.sendall(bytes([5, 5, 0, 1, 0,0,0,0, 0,0])); conn.close(); return

        conn.sendall(bytes([5, 0, 0, 1, 0,0,0,0, 0,0]))
        t1 = threading.Thread(target=pump, args=(conn, up, 'c2u'), daemon=True)
        t2 = threading.Thread(target=pump, args=(up, conn, 'u2c'), daemon=True)
        t1.start(); t2.start()
        t1.join(); t2.join()
    except Exception as e:
        log('handler error: %s' % e)
    finally:
        try: conn.close()
        except Exception: pass
        if ctrl_udp:
            try: ctrl_udp.close()
            except Exception: pass

def udp_echo_server():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(('127.0.0.1', UDP_ECHO_PORT))
    log('UDP echo on 127.0.0.1:%d' % UDP_ECHO_PORT)
    while True:
        data, a = s.recvfrom(65535)
        log('ECHO got %d bytes from %s' % (len(data), a[0]))
        s.sendto(b'echo:' + data, a)

def main():
    if os.path.exists(LOG_FILE):
        os.remove(LOG_FILE)
    threading.Thread(target=udp_echo_server, daemon=True).start()
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((HOST, PORT))
    srv.listen(32)
    log('SOCKS5 listening on %s:%d' % (HOST, PORT))
    while True:
        c, a = srv.accept()
        threading.Thread(target=handle, args=(c, a), daemon=True).start()

if __name__ == '__main__':
    main()

