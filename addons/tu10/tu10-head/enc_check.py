import sys, io
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding="utf-8", errors="replace")
for p in ("src/tu10-head.cpp","include/tu10-head.h","src/tu10-diesel.cpp","include/tu10-diesel.h"):
    b = open(p,"rb").read()
    ok_u = True
    try: t = b.decode("utf-8")
    except Exception: ok_u = False
    print(p, "bytes=",len(b), "utf8=",ok_u, "BOM=",b[:3]==b"\xef\xbb\xbf",
          "кириллица_cp1251=", b.decode("cp1251","replace")[0:0])
    try:
        u = b.decode("utf-8")
        # ищем строку с комментарием
        for line in u.splitlines():
            if "//" in line and any(ord(c)>127 for c in line):
                print("   utf8:", line.strip()[:80]); break
    except Exception:
        c = b.decode("cp1251","replace")
        for line in c.splitlines():
            if "//" in line and any(ord(ch)>127 for ch in line):
                print("   cp1251:", line.strip()[:80]); break
