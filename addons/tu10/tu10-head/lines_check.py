import sys, io
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding="utf-8", errors="replace")
b = open("include/tu10-head.h","rb").read()
u = b.decode("utf-8")
for i, line in enumerate(u.splitlines(), 1):
    if 55 <= i <= 75:
        print(i, repr(line))
