# Zips a folder with "/" separators, as the zip format requires, so it extracts the same on Windows,
# Linux and macOS. Folders get their own entries; files are deflated.
#   python make_zip.py <folder> <out.zip>
import os, sys, zipfile

src, out = sys.argv[1], sys.argv[2]
if os.path.exists(out):
    os.remove(out)
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for root, dirs, files in os.walk(src):
        dirs.sort()
        rel = os.path.relpath(root, src).replace(os.sep, '/')
        if rel != '.':
            z.write(root, rel + '/')
        for f in sorted(files):
            z.write(os.path.join(root, f), (f if rel == '.' else rel + '/' + f))
print('wrote', out)
