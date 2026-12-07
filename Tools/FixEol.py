# Restores each line's original ending (CRLF / LF, taken from HEAD) after an edit that changed them.
# Run from the repo root before committing: python -I Tools/FixEol.py <files>
import subprocess, sys
git = r"C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\TeamFoundation\Team Explorer\Git\cmd\git.exe"
for path in sys.argv[1:]:
    head = subprocess.run([git, "show", "HEAD:" + path], capture_output=True).stdout
    endings = {}
    for line in head.split(b"\n")[:-1]:
        text = line[:-1] if line.endswith(b"\r") else line
        endings.setdefault(text, b"\r\n" if line.endswith(b"\r") else b"\n")
    crlf = head.count(b"\r\n") >= head.count(b"\n") / 2
    cur = open(path, "rb").read()
    out = []
    parts = cur.split(b"\n")
    for i, line in enumerate(parts):
        if i == len(parts) - 1:
            out.append(line)
            break
        text = line[:-1] if line.endswith(b"\r") else line
        out.append(text + endings.get(text, b"\r\n" if crlf else b"\n"))
    open(path, "wb").write(b"".join(out))
    print(path, "done")
