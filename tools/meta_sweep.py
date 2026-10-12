#!/usr/bin/env python3
"""plugins/meta against real libraries (notes/files-search.md f2, f3):
every audio file, picture and video below the roots given read by
ctui-files, then compared with ffprobe.

  tools/meta_sweep.py ROOT... [--query Q] [--jobs N] [--limit N] [--out DIR]

1. `ctui-files --search 'type:audio OR type:image OR type:video' ROOT
   --format=json` (or --query's) with every meta field: one process
   reading each file once, timed (a warm and a cold-ish pass are the
   caller's to arrange).
2. `ctui-files --meta` with covers, in batches: the same files again, the
   covers read too. Run with a SAN=1 build to have ASan watch both.
3. ffprobe per file (--jobs at once): length (within a second or 1 %),
   sample rate, channels, codec, a picture's width and height, a video's
   size, codec and frame rate (within 1 a second). What
   differs is grouped by kind of difference, a few paths each.

Nothing is written but DIR (default: a temporary folder): the JSON lines,
ffprobe's answers and report.txt. Exit 1 when ctui-files crashed or a
sanitizer spoke, else 0 (differences are reported, not failures).
"""
import argparse
import collections
import concurrent.futures
import json
import os
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FILES = os.path.join(ROOT, "ctui-files")
FIELDS = ("title,artist,album,albumartist,genre,date,year,track,disc,length,"
          "codec,bitrate,samplerate,channels,bits,width,height,camera,lens,"
          "taken,iso,vcodec,fps")
QUERY = "type:audio OR type:image OR type:video"
# ffprobe's codec names for ours
CODECS = {"WavPack": {"wavpack"}, "MP3": {"mp3", "mp3float"}, "MP2": {"mp2"}, "MP1": {"mp1"},
          "FLAC": {"flac"}, "Vorbis": {"vorbis"}, "Opus": {"opus"},
          "AAC": {"aac"}, "ALAC": {"alac"}, "APE": {"ape"},
          "Speex": {"speex"}, "AC-3": {"ac3"}, "E-AC-3": {"eac3"},
          "ADPCM": {"adpcm_ms", "adpcm_ima_wav"}, "DTS": {"dts"},
          "TrueHD": {"truehd"}, "WMA": {"wmav1", "wmav2"},
          "WMA Pro": {"wmapro"}, "WMA Lossless": {"wmalossless"},
          "WMA Voice": {"wmavoice"}}
VCODECS = {"H264": {"h264"}, "HEVC": {"hevc"}, "AV1": {"av1"}, "VP9": {"vp9"},
           "VP8": {"vp8"}, "MPEG4": {"mpeg4", "msmpeg4v3"}, "MPEG2": {"mpeg2video"},
           "MPEG1": {"mpeg1video"}, "Theora": {"theora"}, "ProRes": {"prores"},
           "MJPEG": {"mjpeg"}, "FFV1": {"ffv1"}, "H263": {"h263"}, "PNG": {"png"},
           "RGB": {"rawvideo"}, "HuffYUV": {"huffyuv"}, "Cinepak": {"cinepak"},
           "DV": {"dvvideo"}, "WMV7": {"wmv1"}, "WMV8": {"wmv2"},
           "WMV9": {"wmv3"}, "VC-1": {"vc1"}, "Indeo": {"indeo3", "indeo4",
                                                        "indeo5"}}


def env():
    e = dict(os.environ)
    e["CTUI_WM_PLUGIN_PATH"] = os.path.join(ROOT, "plugins")
    e.setdefault("ASAN_OPTIONS", "detect_leaks=1")
    e["LSAN_OPTIONS"] = "suppressions=" + os.path.join(ROOT, "tools",
                                                       "lsan.supp")
    return e


def search(root, out, query):
    t = time.monotonic()
    p = subprocess.run([FILES, "--search", "--format=json", "--no-cache",
                        "--fields=" + FIELDS, "--", query, root],
                       capture_output=True, env=env())
    took = time.monotonic() - t
    # a text field that's missing prints as ""
    rows = [{k: v for k, v in json.loads(l).items() if v != ""}
            for l in p.stdout.decode(errors="replace").splitlines()
            if l.startswith("{")]
    with open(out, "ab") as f:
        f.write(p.stdout)
    return rows, took, p.returncode, p.stderr.decode(errors="replace")


def meta_batches(paths, jobs):
    def one(batch):
        p = subprocess.run([FILES, "--meta", *batch], capture_output=True,
                           env=env())
        return p.returncode, p.stderr.decode(errors="replace")
    bad = []
    batches = [paths[i:i + 200] for i in range(0, len(paths), 200)]
    with concurrent.futures.ThreadPoolExecutor(jobs) as ex:
        for (rc, err), batch in zip(ex.map(one, batches), batches, strict=True):
            if rc > 1 or "Sanitizer" in err or "runtime error" in err:
                bad.append((batch[0], rc, err[-2000:]))
    return bad


def probe(path):
    p = subprocess.run(["ffprobe", "-v", "error", "-show_entries",
                        "format=duration:stream=codec_type,codec_name,"
                        "sample_rate,channels,width,height,avg_frame_rate,"
                        "r_frame_rate:stream_disposition=attached_pic",
                        "-of", "json",
                        path], capture_output=True)
    try:
        return json.loads(p.stdout or b"{}")
    except ValueError:
        return {}


def rate(r):
    try:
        a, b = r.split("/")
        return float(a) / float(b) if float(b) else 0
    except (ValueError, AttributeError):
        return 0


def compare_video(row, video, audio, dur):
    out = []
    if not video:
        return ["ffprobe: no video"] if row.get("vcodec") else []
    if row.get("vcodec") is None:
        return ["no video read"]
    names = VCODECS.get(row["vcodec"])
    name = video.get("codec_name", "")
    if names is None or (name and name not in names):
        out.append(f"vcodec {row['vcodec']} vs {name}")
    if (row.get("width"), row.get("height")) != (video.get("width"),
                                                 video.get("height")):
        out.append("size differs")
    fps = rate(video.get("avg_frame_rate")) or rate(video.get("r_frame_rate"))
    if fps and 1 < fps < 1000 and (row.get("fps") is None
                                   or abs(row["fps"] - fps) > 1):
        out.append("fps differs")
    length = row.get("length")
    if dur > 0 and (length is None or abs(length - dur) > max(1.0, dur / 100)):
        out.append("length differs")
    if audio and row.get("codec") is None:
        out.append("its sound not read")
    elif audio and str(row.get("samplerate")) != str(audio.get("sample_rate")):
        out.append("its sound's rate differs")
    return out


def compare(row, pr):
    out = []
    streams = pr.get("streams") or []
    audio = next((s for s in streams if s.get("codec_type") == "audio"), None)
    video = next((s for s in streams if s.get("codec_type") == "video"
                  and not (s.get("disposition") or {}).get("attached_pic")),
                 None)
    if row.get("mime", "").startswith("video/"):
        try:
            dur = float(pr.get("format", {}).get("duration") or 0)
        except ValueError:
            dur = 0
        return compare_video(row, video, audio, dur)
    if row.get("mime", "").startswith("image/"):
        video = next((s for s in streams if s.get("codec_type") == "video"),
                     None)
        if "svg" in row["mime"]:
            return []  # meta leaves vectors out
        if not video:
            return ["ffprobe: no picture"] if row.get("width") else []
        if row.get("width") is None:
            return ["no size read"]
        w, h = video.get("width"), video.get("height")
        if (row["width"], row["height"]) not in ((w, h), (h, w)):
            out.append("size differs")
        return out
    if not audio:
        return ["ffprobe: no audio"] if row.get("codec") else []
    if not any(row.get(k) is not None for k in ("codec", "samplerate",
                                                 "title", "artist")):
        return ["nothing read"]
    try:
        dur = float(pr.get("format", {}).get("duration") or 0)
    except ValueError:
        dur = 0
    length = row.get("length")
    if dur > 0 and (length is None or abs(length - dur) > max(1.0, dur / 100)):
        out.append("length differs")
    if str(row.get("samplerate")) != str(audio.get("sample_rate")):
        out.append("rate differs")
    if row.get("channels") != audio.get("channels"):
        out.append("channels differ")
    names = CODECS.get(row.get("codec"))
    name = audio.get("codec_name", "")
    if names is not None and name and name not in names:
        out.append(f"codec {row['codec']} vs {name}")
    if row.get("codec") == "PCM" and not name.startswith("pcm_"):
        out.append(f"codec PCM vs {name}")
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("roots", nargs="+")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--limit", type=int, default=0,
                    help="ffprobe at most this many (0: all)")
    ap.add_argument("--query", default=QUERY,
                    help="what's read (default: %(default)s)")
    ap.add_argument("--out")
    a = ap.parse_args()
    out = a.out or tempfile.mkdtemp(prefix="meta-sweep-")
    os.makedirs(out, exist_ok=True)
    report = []
    say = lambda s: (print(s, flush=True), report.append(s))
    failed = False
    rows = []
    for root in a.roots:
        r, took, rc, err = search(root, os.path.join(out, "search.ndjson"),
                                  a.query)
        say(f"{root}: {len(r)} files read in {took:.1f} s (exit {rc})")
        if rc > 1 or "Sanitizer" in err or "runtime error" in err:
            failed = True
            say("  ctui-files --search failed:\n" + err[-3000:])
        rows += r
    by = collections.Counter(
        x.get("vcodec") or x.get("codec")
        or ("image" if x.get("mime", "").startswith("image/") else "no codec")
        for x in rows)
    say("by codec: " + ", ".join(f"{k} {v}" for k, v in by.most_common()))
    unread = collections.Counter(
        x["mime"] for x in rows if not x.get("mime", "").startswith("image/")
        and not any(x.get(k) is not None for k in ("codec", "samplerate",
                                                   "title", "artist",
                                                   "vcodec")))
    say(f"audio and video with nothing read: {sum(unread.values())} ("
        + ", ".join(f"{k} {v}" for k, v in unread.most_common(8)) + ")")
    t = time.monotonic()
    bad = meta_batches([x["path"] for x in rows], a.jobs)
    say(f"--meta with covers over them all: {time.monotonic() - t:.1f} s, "
        f"{len(bad)} batches failed")
    for path, rc, err in bad[:5]:
        failed = True
        say(f"  from {path}: exit {rc}\n{err}")
    sample = rows if not a.limit else rows[:a.limit]
    t = time.monotonic()
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        probes = list(ex.map(lambda x: probe(x["path"]), sample))
    say(f"ffprobe over {len(sample)}: {time.monotonic() - t:.1f} s")
    groups = collections.defaultdict(list)
    for row, pr in zip(sample, probes, strict=True):
        for d in compare(row, pr):
            groups[d].append(row["path"])
    with open(os.path.join(out, "differ.json"), "w") as f:
        json.dump(groups, f, indent=1)
    agree = len(sample) - len({p for v in groups.values() for p in v})
    say(f"agree with ffprobe: {agree} of {len(sample)}")
    for k, v in sorted(groups.items(), key=lambda kv: -len(kv[1])):
        say(f"  {k}: {len(v)}")
        for p in v[:4]:
            say(f"    {p}")
    with open(os.path.join(out, "report.txt"), "w") as f:
        f.write("\n".join(report) + "\n")
    print(f"(everything in {out})")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
