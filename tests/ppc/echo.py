# For linuxinit.c's network test: sends back whatever comes in on port 7007.
import socket, threading
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("127.0.0.1", 7007)); s.listen(4)
def echo(c):
    while d := c.recv(65536): c.sendall(d)
    c.close()
while True: threading.Thread(target=echo, args=(s.accept()[0],), daemon=True).start()
