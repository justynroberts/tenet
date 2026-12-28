# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy==2.2.*"]
# ///
"""Builds core/MoreWaves.inc, the second set of sampled wavetables. Both sources are CC0 1.0 (public domain):
  VCSL, the Versilian Community Sample Library    https://github.com/sgossner/VCSL            recorded instruments
  WaveEdit Online                                 https://waveeditonline.com                  tables made by its users
    (read from the copies in https://github.com/atsushieno/open-vital-resources). Only tables their makers describe as their
    own work are used: many others there are samples of commercial synths, whatever their licence says.

  uv run tools/build_more_waves.py <folder for the downloads> core/MoreWaves.inc

Each table has 12 frames of 512 points. For a recording, a frame is the strength of each harmonic at one moment, and all frames share one
set of phases, so they morph without cancelling. Partials between two harmonics (bells, bars, gongs) move to the nearer one: a single cycle
cannot hold them otherwise. Recordings run dark to bright; WaveEdit tables keep their own order."""
import base64, json, re, struct, sys, urllib.parse, urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import numpy as np

OUT, KEYS, HARM = 512, 12, 250
V = "https://raw.githubusercontent.com/sgossner/VCSL/HEAD/"
W = "https://raw.githubusercontent.com/atsushieno/open-vital-resources/HEAD/WaveEditOnline/Wavetables/"
# name, folder, files, kind. @ gives the pitch in Hz where it cannot be read from the sound. pitched: a steady harmonic tone. struck: bars and bells, tuned to their lowest strong partial.
VCSL = [
    ("Harmonica", "Aerophones/Free Aerophones/Harmonica-Hohner-Special20-C/Sustains/", ["Soft/Hohner-Special20_Soft_C3", "Normal/Hohner-Special20_Normal_C3", "Vib/Hohner-Special20_Vib_C3"], "pitched"),
    ("Recorder", "Aerophones/Edge-blown Aerophones/Baroque Alto Recorder/Sustain/", ["AltRecorder_Sus_F3_rr1_Main", "AltRecorder_Sus_C4_rr1_Main"], "pitched"),
    ("Ocarina", "Aerophones/Edge-blown Aerophones/Ocarina, Typical/Sustains/Sus/", ["StdOcarina_Sus_A3", "StdOcarina_Sus_D4"], "pitched"),
    ("Pipe organ", "Aerophones/Edge-blown Aerophones/Pipe Organ/", ["Quiet/NT5_Man3Quiet_C3_rr1", "Loud/Rode_Man3Open_C2", "Loud/Rode_Man3Open_C3"], "pitched"),
    ("Chamber organ", "Aerophones/Edge-blown Aerophones/Renaissance Organ/", ["8'/RenOrgan_8foot_Room_C2_rr1", "4'/RenOrgan_4foot_Room_C2_rr1", "Full/RenOrgan_Full_Room_C2_rr1"], "pitched"),
    ("Didgeridoo", "Aerophones/Lip Aerophones/Didgeridoo/", ["Didgeridoo1_Sus2_Main", "Didgeridoo1_Sus8_Main"], "pitched"),
    ("Tenor sax", "Aerophones/Reed Aerophones/Tenor Saxophone/Non-Vibrato/", ["BrettTenor_NV_Main_C3_vl2_rr1", "BrettTenor_NV_Main_C2_vl2_rr1", "BrettTenor_NV_Main_C2_vl3_rr1"], "pitched"),
    ("Harp", "Chordophones/Composite Chordophones/Concert Harp/", ["KSHarp_C3_mf3", "KSHarp_C3_f2"], "pitched"),
    ("Zither", "Chordophones/Zithers/Dan Tranh/Normal/", ["C#2_mf_1", "C#2_ff_1@140"], "pitched"),
    ("Harpsichord", "Chordophones/Zithers/Harpsichord, French/Sustains/", ["Harpsi2_Normal_C2_rr1_Main", "Harpsi2_Normal_C3_rr1_Main"], "pitched"),
    ("Bowed psaltery", "Chordophones/Zithers/Psaltery, Bowed and Plucked/LongBow/", ["BowedPsaltery_C4_Main_LongBow_rr1", "BowedPsaltery_A#3_Main_LongBow_rr2"], "pitched"),
    ("Strumstick", "Chordophones/Composite Chordophones/Strumstick/Finger/", ["Strumstick_Finger_Str1_Main_D2_vl1_rr1", "Strumstick_Finger_Str1_Main_D2_vl3_rr1"], "pitched"),
    ("Grand piano", "Chordophones/Zithers/Grand Piano, Steinway B/Sus/", ["JHPiano_Sus_Close_C2_vl2_rr1", "JHPiano_Sus_Close_C2_vl4_rr1"], "pitched"),
    ("Upright piano", "Chordophones/Zithers/Upright Piano, Knight/Sustains/", ["Player_vl1_rr1_A2", "Player_vl2_rr1_A2"], "pitched"),
    ("Glass rim", "Idiophones/Friction Idiophones/Wine Glasses/Sustains/", ["Slow/glass2_F#4_Slow_1_Main", "Slow/glass4_D5_Slow_2_Main"], "struck"),
    ("Kalimba", "Idiophones/Plucked Idiophones/Kalimba, Tanzania/", ["MBira3_pluck_Main_C#2_k10_50_100_rr2", "MBira3_pluck_Main_D#3_k7_50_100_rr2"], "struck"),
    ("Marimba", "Idiophones/Struck Idiophones/Marimba/", ["Marimba_hit_Outrigger_C2_soft_01", "Marimba_hit_Outrigger_C2_loud_01"], "struck"),
    ("Vibraphone", "Idiophones/Struck Idiophones/Vibraphone/", ["Soft Mallets/Vibes_soft_A2_v1_rr1_Main", "Hard Mallets/Vibes_hard_A2_v3_rr1_Main", "Bowed/Vibes_bowed_A2_rr1_Main"], "struck"),
    ("Hand chimes", "Idiophones/Struck Idiophones/Hand Chimes/", ["sus_C3_r01_main", "sus_C4_r01_main"], "struck"),
    ("Tubular bells", "Idiophones/Struck Idiophones/Tubular Bells 1/", ["chimes_C3_pp_rr2@524", "chimes_C3_f_rr1"], "struck"),
    ("Glockenspiel", "Idiophones/Struck Idiophones/Glockenspiel/", ["glock_soft_G4_01", "glock_loud_G4_01"], "struck"),
    ("Gong", "Idiophones/Struck Idiophones/Gong 1/", ["gong_p", "gong_f"], "struck"),
    ("Balafon", "Idiophones/Struck Idiophones/Balafon/", ["Soft Mallet/EthnicXylo_softM_C4_vl1_rr1_Mid@516", "Hard Mallet/EthnicXylo_hardM_C4_vl3_rr1_Mid"], "struck"),
    ("Timpani", "Membranophones/Struck Membranophones/Timpani 1/Hit/", ["Timpani2_Hit_v2_rr1_Sum", "Timpani2_Hit_v4_rr1_Sum"], "struck"),
]
WAVEEDIT = [("Twisted", "TWISTED_"), ("Shuffled sine", "SINE_SPE"), ("Rough square", "SPECTR00"), ("Ring shaper", "RINGSHAP"), ("Growl", "HMMMMMMM"),
            ("Fourier one", "FOURIER"), ("Fourier two", "FOURIER2"), ("Phase sweep", "CZ-ISH"), ("Feedback", "FEEDBACK"), ("Complex FM", "FM_-_COM"),
            ("Ringed saw", "SAW_RING"), ("Upper harmonics", "HIENHARM"), ("Bowed cymbal", "BOWED_00"), ("Bowed metal", "BOWING"),
            ("Bent saw", "SAW_BEND"), ("Width saw", "PWN_SAW"), ("Talking", "TALKING")]


def fetch(url, to):
    if not to.exists():
        to.parent.mkdir(parents=True, exist_ok=True)
        with urllib.request.urlopen(url, timeout=60) as r: data = r.read()
        to.write_bytes(data)
    return to.read_bytes()


def wav(b):
    at, fmt, data = 12, None, None
    while at + 8 <= len(b):
        n = struct.unpack("<I", b[at + 4:at + 8])[0]
        if b[at:at + 4] == b"fmt ": fmt = struct.unpack("<HHIIHH", b[at + 8:at + 24])
        if b[at:at + 4] == b"data": data = b[at + 8:at + 8 + n]
        at += 8 + n + (n & 1)
    _, ch, sr, _, _, bits = fmt
    if bits == 24:
        a = np.frombuffer(data[:len(data) // 3 * 3], np.uint8).reshape(-1, 3).astype(np.int32)
        x = ((a[:, 0] << 8 | a[:, 1] << 16 | a[:, 2] << 24) >> 8) / 8388608.0
    else: x = np.frombuffer(data[:len(data) // 2 * 2], "<i2") / 32768.0
    return x[:len(x) // ch * ch].reshape(-1, ch)[:, 0], sr


def pitch(x, sr, name, kind):
    """x: a stretch of the steady part."""
    n = 1 << 17
    m = np.abs(np.fft.rfft(x * np.hanning(len(x)), n)); hz = np.arange(len(m)) * sr / n
    m[hz < 35] = 0
    if kind == "struck":  # the lowest partial within 20 dB of the strongest
        strong = np.flatnonzero((m[1:-1] > m[:-2]) & (m[1:-1] >= m[2:]) & (m[1:-1] > m.max() * 0.1)) + 1
        return hz[strong[0]]
    r = np.fft.irfft(np.abs(np.fft.rfft(x, n * 2)) ** 2)[:n]
    lags = np.arange(int(sr / 1200), int(sr / 45)); v = r[lags] / r[0] * len(x) / np.maximum(1, len(x) - lags)
    note = re.search(r"(?:^|_)([A-G]#?)\d", name)
    if note:  # the file name gives the note; its octave numbers are not to be trusted
        pc = {"C": 0, "C#": 1, "D": 2, "D#": 3, "E": 4, "F": 5, "F#": 6, "G": 7, "G#": 8, "A": 9, "A#": 10, "B": 11}[note[1]]
        off = (12 * np.log2(sr / lags / 440) + 69 - pc + 6) % 12 - 6; v = np.where(np.abs(off) < 0.7, v, -1)
    peaks = np.flatnonzero((v[1:-1] >= v[:-2]) & (v[1:-1] >= v[2:]) & (v[1:-1] > 0.88 * v.max())) + 1
    return sr / lags[peaks[0] if len(peaks) else v.argmax()]


def moments(raw, name, kind, count):
    x, sr = wav(raw); name, _, given = name.partition("@")
    hop = sr // 200; env = np.sqrt([np.mean(x[i:i + hop] ** 2) + 1e-14 for i in range(0, len(x) - hop, hop)])
    top = int(env.argmax()); start = int(np.flatnonzero(env > env.max() * 0.3)[0])
    late = np.flatnonzero(env > env.max() * 0.02); end = int(late[-1])
    mid = x[(start + 20) * hop:][: int(sr * 0.5)]
    f0 = float(given) if given else pitch(mid, sr, name, kind)
    size = int(max(8 * sr / f0, 0.06 * sr)); a, b = (start + 4) * hop, max((start + 5) * hop, end * hop - size)
    # evenly spread for a held tone, crowded towards the attack for one that dies away
    decays = np.mean(env[len(env) * 2 // 3:]) < 0.35 * env.max()
    ts = a + (b - a) * np.linspace(0, 0.95, count) ** (2.2 if decays else 1.0)
    out = []
    for t in ts:
        s = x[int(t):int(t) + size]
        if len(s) < size // 2: continue
        n = 1 << 16; p = np.abs(np.fft.rfft(s * np.hanning(len(s)), n)) ** 2
        k = np.arange(1, HARM + 1); lo = np.round((k - 0.5) * f0 * n / sr).astype(int); hi = np.round((k + 0.5) * f0 * n / sr).astype(int)
        amp = np.array([np.sqrt(p[l:h].sum()) if h < len(p) and (k0 * f0 < min(18000, sr * 0.45)) else 0 for k0, l, h in zip(k, lo, hi)])
        amp[amp < amp.max() * 10 ** (-58 / 20)] = 0  # room and tape noise
        out.append(amp)
    print(f"    {name[:44]:44s} {f0:7.1f} Hz  {len(out)} moments", file=sys.stderr)
    return out


def recording(folder, spec):
    name, where, files, kind = spec; frames = []
    for f in files:
        path = f.split("@")[0]
        raw = fetch(V + urllib.parse.quote(where + path + ".wav"), folder / "vcsl" / name / (path.replace("/", "_") + ".wav"))
        frames += moments(raw, f.split("/")[-1], kind, -(-24 // len(files)))
    amps = np.array(frames); amps[:, 0] = np.maximum(amps[:, 0], 0.3 * np.sqrt((amps ** 2).sum(1)))  # an overtone alone would read as another note
    amps /= np.sqrt((amps ** 2).sum(1, keepdims=True))
    k = np.arange(1, HARM + 1); amps = amps[np.argsort((amps ** 2 * k).sum(1))]
    amps = amps[np.round(np.linspace(0, len(amps) - 1, KEYS)).astype(int)]
    turn = np.exp(2j * np.pi * np.outer(k, np.arange(OUT)) / OUT); best = None
    for seed in range(60):  # the phases that keep the peaks lowest, so the table is not quieter than its neighbours
        ph = np.random.default_rng(seed).uniform(-np.pi, np.pi, HARM); ph[0] = -np.pi / 2
        x = ((amps * np.exp(1j * ph)) @ turn).real; pk = np.abs(x).max()
        if best is None or pk < best[0]: best = (pk, x)
    return best[1]


def table(folder, spec):
    name, file = spec
    j = json.loads(fetch(W + urllib.parse.quote(file) + ".vitaltable", folder / "weo" / (file + ".vitaltable")))
    fr = np.frombuffer(base64.b64decode(j["groups"][0]["components"][0]["audio_file"]), "<i2").astype(float).reshape(-1, 256)  # 64 cycles of 256
    h = np.fft.rfft(fr, axis=1) * 2 / fr.shape[1]; top = min(HARM, h.shape[1] - 2); h = h[:, 1:top + 1]
    k = np.arange(1, top + 1); turn = np.exp(2j * np.pi * np.outer(k, np.arange(OUT)) / OUT)
    e = (np.abs(h) ** 2).sum(1); h = h[e > e.max() * 1e-4]; h /= np.sqrt((np.abs(h) ** 2).sum(1))[:, None]
    h = h * np.exp(1j * np.outer(-np.pi / 2 - np.angle(h[:, 0]), k))  # neighbours line up on the fundamental
    crest = np.abs((h @ turn).real).max(1)  # for a frame of this level, over 1/sqrt(2) times its peak factor
    # without a fundamental the ear hears another note, and one very spiky frame makes the whole table quiet
    good = h[(np.abs(h[:, 0]) ** 2 > 0.08) & (crest < 4.5 / np.sqrt(2))]
    print(f"  {name:16s} {len(good):3d} of {len(fr)} frames are usable", file=sys.stderr)
    return None if len(good) < 16 else (good[np.round(np.linspace(0, len(good) - 1, KEYS)).astype(int)] @ turn).real


def main():
    folder, out = Path(sys.argv[1]), Path(sys.argv[2])
    with ThreadPoolExecutor(8) as ex: made = list(ex.map(lambda s: recording(folder, s), VCSL)) + list(ex.map(lambda s: table(folder, s), WAVEEDIT))
    lines = ["// Generated by tools/build_more_waves.py from VCSL and WaveEdit Online (both CC0). Do not edit by hand."]; kept = []
    for (name, *_), x in zip(VCSL + WAVEEDIT, made):
        if x is None: continue
        v = np.round(x / np.abs(x).max() * 32000).astype(int); kept.append(name)
        lines += [f"{{ {KEYS}, {{ // {name}"] + [",".join(map(str, r)) + "," for r in v] + ["} },"]
    out.write_text("\n".join(lines) + "\n")
    print(len(kept), "tables:", ", ".join(f'"{n}"' for n in kept))


main()
