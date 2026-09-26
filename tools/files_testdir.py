#!/usr/bin/env python3
"""A playground for ctui-files: a tree with the cases worth trying by hand.

  tools/files_testdir.py [DIR] [--big MB] [--reset]

DIR defaults to ~/ctui-files-test. It's made fresh; --reset first removes
an existing one -- only if it holds the .ctui-files-test marker this
script writes, so it never deletes a directory it didn't make. --big adds
a file of that many MB (random bytes: the copy progress box needs a copy
slower than a moment; a sparse file copies too fast).

What's in it:
  names/     sorting and odd names: a2/a10 (natural order), blanks,
             Unicode, wide characters, a '$', a leading dash, a newline,
             long names, dotfiles
  links/     links to a file, to a folder, a broken one, a loop
  text/      a README, C, a script (executable), a long-line file, a
             200 KB log (the preview cuts at 64 KB), an empty file
  images/    PNG, SVG, a JPEG-named non-image (previews: MIME vs bytes);
             with magick/ffmpeg also a JPEG photo, a PDF and a video
             (thumbnails)
  binary/    random bytes, a zip-named file, a FIFO
  conflict/  the same names as text/ with other contents: paste text/'s
             files here for the Replace/Skip/Keep both box; a sub folder
             for merging
  many/      2000 small files (scrolling, filter, a slower copy)
  deep/      a/b/c/d/e/f with a file at the bottom
  readonly/  a folder you can't write into (error paths); make it
             writable again with chmod before removing it by hand
  empty/     nothing
"""
import argparse
import os
import random
import shutil
import struct
import subprocess
import sys
import zlib

MARKER = '.ctui-files-test'


def write(path, data, mode=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb' if isinstance(data, bytes) else 'w') as f:
        f.write(data)
    if mode is not None:
        os.chmod(path, mode)


def png(w, h):
    """a small gradient, as PNG bytes"""
    # each row: filter byte 0, then RGB per pixel
    rows = b''.join(b'\0' + b''.join(bytes((x * 255 // w, y * 255 // h, 160))
                                     for x in range(w))
                    for y in range(h))

    def chunk(kind, body):
        c = struct.pack('>I', len(body)) + kind + body
        return c + struct.pack('>I', zlib.crc32(kind + body) & 0xffffffff)
    return (b'\x89PNG\r\n\x1a\n' +
            chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))


def build(root, big_mb):
    rnd = random.Random(59)
    write(os.path.join(root, MARKER),
          'made by ctui-wm tools/files_testdir.py; --reset may remove this '
          'directory\n')
    write(os.path.join(root, 'README.txt'), __doc__)

    n = os.path.join(root, 'names')
    for name in ('a2.txt', 'a10.txt', 'a1.txt', 'B.txt', 'b.txt',
                 'with blanks  here.txt', 'ünïcödé.txt', '日本語のファイル.txt',
                 'emoji 🎉.txt', '$HOME.txt', '-dash.txt', 'new\nline.txt',
                 'x' * 200 + '.txt', '.hidden', '.config-like.rc',
                 'no-extension', 'many.dots.in.name.tar.gz'):
        write(os.path.join(n, name), f'{name!r}\n')
    os.makedirs(os.path.join(n, 'Folder'), exist_ok=True)
    os.makedirs(os.path.join(n, 'folder b'), exist_ok=True)

    t = os.path.join(root, 'text')
    write(os.path.join(t, 'README.md'),
          '# ctui-files test\n\nA *markdown* file.\n\n- one\n- two\n')
    write(os.path.join(t, 'main.c'),
          '#include <stdio.h>\n\nint main(void) {\n  puts("hi");\n  '
          'return 0;\n}\n')
    write(os.path.join(t, 'run.sh'), '#!/bin/sh\necho hello\n', 0o755)
    write(os.path.join(t, 'long-lines.txt'),
          ''.join(f'{i:03} ' + 'lorem ipsum dolor sit amet ' * 12 + '\n'
                  for i in range(40)))
    write(os.path.join(t, 'big.log'),
          ''.join(f'2026-09-26 12:{i // 60 % 60:02}:{i % 60:02} line {i} '
                  'something happened here\n' for i in range(4000)))
    write(os.path.join(t, 'empty.txt'), '')

    i = os.path.join(root, 'images')
    write(os.path.join(i, 'gradient.png'), png(64, 48))
    write(os.path.join(i, 'wide.png'), png(320, 40))
    write(os.path.join(i, 'circle.svg'),
          '<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64">'
          '<circle cx="32" cy="32" r="28" fill="#c678dd"/></svg>\n')
    write(os.path.join(i, 'not-really.jpg'), 'plain text, named .jpg\n')
    # thumbnail kinds, made by the tools that also make their previews
    quiet = dict(stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if shutil.which('magick'):
        subprocess.run(['magick', '-size', '1200x800', 'plasma:fractal',
                        os.path.join(i, 'photo.jpg')], **quiet)
        subprocess.run(['magick', '-size', '300x400', 'xc:white', '-fill',
                        'black', '-pointsize', '30', '-annotate', '+20+60',
                        'PDF page', os.path.join(i, 'doc.pdf')], **quiet)
    if shutil.which('ffmpeg'):
        subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i',
                        'testsrc=duration=5:size=640x360:rate=25',
                        '-pix_fmt', 'yuv420p', os.path.join(i, 'clip.mp4')],
                       **quiet)

    b = os.path.join(root, 'binary')
    write(os.path.join(b, 'random.bin'), rnd.randbytes(64 * 1024))
    write(os.path.join(b, 'fake.zip'), b'PK\x03\x04' + rnd.randbytes(512))
    os.mkfifo(os.path.join(b, 'fifo'))

    c = os.path.join(root, 'conflict')
    for name in ('README.md', 'main.c', 'run.sh'):
        write(os.path.join(c, name), f'the conflict/ version of {name}\n')
    write(os.path.join(c, 'sub', 'kept.txt'), 'already in conflict/sub\n')
    write(os.path.join(root, 'text', 'sub', 'added.txt'),
          'from text/sub: merges into conflict/sub\n')

    m = os.path.join(root, 'many')
    os.makedirs(m, exist_ok=True)
    for k in range(2000):
        with open(os.path.join(m, f'file-{k:04}.txt'), 'w') as f:
            f.write(f'{k}\n' * (k % 50 + 1))

    write(os.path.join(root, 'deep', 'a', 'b', 'c', 'd', 'e', 'f',
                       'bottom.txt'), 'the bottom\n')

    l = os.path.join(root, 'links')
    os.makedirs(l, exist_ok=True)
    os.symlink('../text/README.md', os.path.join(l, 'to-file'))
    os.symlink('../deep', os.path.join(l, 'to-folder'))
    os.symlink('../nowhere', os.path.join(l, 'broken'))
    os.symlink('loop-b', os.path.join(l, 'loop-a'))
    os.symlink('loop-a', os.path.join(l, 'loop-b'))

    os.makedirs(os.path.join(root, 'empty'), exist_ok=True)

    r = os.path.join(root, 'readonly')
    write(os.path.join(r, 'locked.txt'), 'in a folder you cannot write\n')
    os.chmod(r, 0o555)

    if big_mb:
        with open(os.path.join(root, f'big-{big_mb}M.bin'), 'wb') as f:
            for _ in range(big_mb):
                f.write(rnd.randbytes(1 << 20))


def remove(root):
    if not os.path.exists(os.path.join(root, MARKER)):
        sys.exit(f'files_testdir: {root} has no {MARKER}: not removing it')
    for dirpath, dirs, _ in os.walk(root):
        for d in dirs:
            p = os.path.join(dirpath, d)
            if not os.path.islink(p):
                os.chmod(p, 0o755)
    shutil.rmtree(root)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('dir', nargs='?',
                    default=os.path.expanduser('~/ctui-files-test'))
    ap.add_argument('--big', type=int, default=0, metavar='MB')
    ap.add_argument('--reset', action='store_true')
    a = ap.parse_args()
    root = os.path.abspath(a.dir)
    if os.path.exists(root):
        if not a.reset:
            sys.exit(f'files_testdir: {root} exists (--reset remakes it)')
        remove(root)
    build(root, a.big)
    print(root)


if __name__ == '__main__':
    main()
