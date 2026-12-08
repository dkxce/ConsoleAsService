#!/usr/bin/env python3
# РўРµСЃС‚РѕРІС‹Р№ HTTPS-РїСЂРѕРєСЃРё: TLS + HTTP CONNECT. РџРѕСЂС‚ 8443.
import socket, ssl, threading, time, os

HOST = '127.0.0.1'
PORT = 8443
BASE = os.path.dirname(os.path.abspath(__file__))
LOG_FILE = os.path.join(BASE, 'proxy_https-log.txt')
CERT = os.path.join(BASE, 'proxy_cert.pem')
KEY = os.path.join(BASE, 'proxy_key.pem')

def log(msg):
    line = '[%s] %s' % (time.strftime('%H:%M:%S'), msg)
    print(line, flush=True)
    with open(LOG_FILE, 'a', encoding='utf-8') as f:
        f.write(line + '\n')

def pump(src, dst):
    try:
        while True:
            b = src.recv(65536)
            if not b:
                break
            dst.sendall(b)
    except Exception:
        pass
    finally:
        try:
            dst.shutdown(socket.SHUT_WR)
        except Exception:
            pass

def handle(conn, addr):
    try:
        data = b''
        while b'\r\n\r\n' not in data:
            chunk = conn.recv(4096)
            if not chunk:
                return
            data += chunk
        head = data.split(b'\r\n\r\n')[0].decode('latin1')
        first = head.split('\r\n')[0]
        log('TLS-CONNECT request: %s' % first)
        parts = first.split()
        if len(parts) < 2 or parts[0].upper() != 'CONNECT':
            conn.sendall(b'HTTP/1.1 405 Method Not Allowed\r\n\r\n')
            return
        hostport = parts[1]
        host, _, port = hostport.rpartition(':')
        port = int(port)
        log('CONNECT %s:%d (over TLS)' % (host, port))
        try:
            up = socket.create_connection((host, port), timeout=10)
        except Exception as e:
            log('upstream fail: %s' % e)
            conn.sendall(b'HTTP/1.1 502 Bad Gateway\r\n\r\n')
            return
        conn.sendall(b'HTTP/1.1 200 Connection established\r\n\r\n')
        t1 = threading.Thread(target=pump, args=(conn, up), daemon=True)
        t2 = threading.Thread(target=pump, args=(up, conn), daemon=True)
        t1.start(); t2.start()
        t1.join(); t2.join()
    except Exception as e:
        log('handler error: %s' % e)
    finally:
        try: conn.close()
        except Exception: pass

def main():
    if os.path.exists(LOG_FILE):
        os.remove(LOG_FILE)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(certfile=CERT, keyfile=KEY)
    ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((HOST, PORT))
    srv.listen(16)
    log('HTTPS proxy (TLS+CONNECT) listening on %s:%d' % (HOST, PORT))
    while True:
        c, a = srv.accept()
        try:
            tc = ctx.wrap_socket(c, server_side=True)
        except Exception as e:
            log('tls accept failed: %s' % e)
            try: c.close()
            except Exception: pass
            continue
        threading.Thread(target=handle, args=(tc, a), daemon=True).start()

if __name__ == '__main__':
    main()
