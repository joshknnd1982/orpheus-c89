import os, sys, time, threading, ctypes
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, "fakenvda"), os.path.join(HERE, "build")]
import nvwave, synthDriverHandler as sdh
from speech.commands import *
import orpheus

events = []
def _idx(synth, index):
    events.append(("index", index)); nvwave.LOG.append(("index", len(s._player.audio)))
sdh.synthIndexReached.register(_idx)
done = threading.Event()
sdh.synthDoneSpeaking.register(lambda synth: (events.append(("done",)), done.set()))

assert orpheus.SynthDriver.check()
s = orpheus.SynthDriver()
import speech.commands as sc; sc._Prosody.synth = s
print("voices:", [(v.id, v.displayName, v.language) for v in s.availableVoices.values()])
print("variants:", list(s.availableVariants), "rate/pitch/infl/vol:", s.rate, s.pitch, s.inflection, s.volume)
assert s.availableVoices["0"].displayName == "U S English"

# reference: the engine speaking text with the driver's settings, no index marks
dll = orpheus._dll
chunks = []
REFCB = orpheus.OUTPUT_CALLBACK(lambda c, p, n, m, nm: chunks.append(ctypes.string_at(p, n * 2)) if n else None)
ref = dll.orp_open_dir(orpheus._ansiPath(orpheus._LIB_DIR), int(s._sampleRate), REFCB, None)
def engine(text, extra=()):
    del chunks[:]
    cmds = [(0, p, v) for p, v in sorted(s._params.items())] + list(extra)
    arr = (orpheus.OrpCommand * len(cmds))()
    for k, (pos, p, v) in enumerate(cmds):
        arr[k].pos, arr[k].param, arr[k].value = pos, p, v
    codes = orpheus._encodeText(text)
    dll.orp_speak(ref, arr, len(cmds), (ctypes.c_ushort * len(codes))(*codes), len(codes))
    while dll.orp_tick(ref): pass
    return b"".join(chunks)

def run(seq, timeout=60):
    events.clear(); done.clear(); s._player.audio = bytearray(); del nvwave.LOG[:]
    t0 = time.time(); s.speak(seq); assert done.wait(timeout), "no synthDoneSpeaking"
    return time.time() - t0

# 1. say all: one utterance, indexes in order after their audio
lines = ["Hello world, this is a test.", "The quick brown fox jumps over the lazy dog.", "I have 123 apples and $4.50."]
seq = []
for i, line in enumerate(lines):
    seq += [line, IndexCommand(i + 1)]
dt = run(seq)
print("events:", events, "%.2fs" % dt)
assert events == [("index", 1), ("index", 2), ("index", 3), ("done",)], events
same = bytes(s._player.audio) == engine(" ".join(lines))
print("say all audio == one utterance without marks:", same)
assert same
pos = [v // 2 for k, v in nvwave.LOG if k == "index"]
first = len(engine(lines[0])) // 2
print("index positions (samples):", pos, "first sentence alone:", first)
assert pos == sorted(pos) and pos[-1] == len(s._player.audio) // 2
assert abs(pos[0] - first) < int(s._sampleRate) // 2, "first index far from the end of sentence 1"

# indexes between words of one sentence
words = "one two three four five six seven eight nine ten".split()
seq = []
for i, w in enumerate(words):
    seq += [IndexCommand(100 + i), w]
seq.append(IndexCommand(200))
run(seq)
got = [e[1] for e in events if e[0] == "index"]
print("word indexes:", got)
assert got == list(range(100, 110)) + [200]
pos = [v // 2 for k, v in nvwave.LOG if k == "index"]
assert pos == sorted(pos) and len(set(pos)) >= 8, pos

# 2. "Start" "button" is one utterance
run(["Start", "button", IndexCommand(4)])
# (the engine's noise generator runs on from utterance to utterance, so
# only the first utterance after opening can be compared sample by sample)
assert len(s._player.audio) == len(engine("Start button")) and events == [("index", 4), ("done",)]

# 3. cancel in the middle
events.clear(); done.clear()
s.speak(["This is a long sentence that will be interrupted before it ends. " * 5, IndexCommand(9)])
time.sleep(0.3); s.cancel(); time.sleep(1.0)
print("after cancel:", events, "stops", s._player.stopped)
assert ("done",) not in events and ("index", 9) not in events

# 4. commands
dt = run([CharacterModeCommand(True), "abc", CharacterModeCommand(False), PitchCommand(offset=30), "Capital",
          PitchCommand(), BreakCommand(250), "end", IndexCommand(5)])
print("commands:", events)
assert events == [("index", 5), ("done",)]
# capital letters: NVDA raises the pitch before the letter and resets it after
def f0(data, rate):
    import struct
    x = struct.unpack("<%dh" % (len(data) // 2), data)
    best, bi = 0, 0
    for i in range(0, len(x) - 2048, 256):
        e = sum(v * v for v in x[i:i + 1024:4])
        if e > best: best, bi = e, i
    seg = x[bi:bi + 1024]; lags = range(rate // 600, rate // 50)
    ac = [sum(seg[j] * seg[j + L] for j in range(0, 1024 - L, 2)) for L in lags]
    return rate / lags[ac.index(max(ac))]
run([CharacterModeCommand(True), "a", CharacterModeCommand(False), IndexCommand(1)])
low = f0(bytes(s._player.audio), int(s._sampleRate))
run([PitchCommand(offset=30), CharacterModeCommand(True), "A", CharacterModeCommand(False), PitchCommand(), IndexCommand(1)])
high = f0(bytes(s._player.audio), int(s._sampleRate))
run(["word", PitchCommand(offset=30), CharacterModeCommand(True), "B", CharacterModeCommand(False), PitchCommand(), "end", IndexCommand(1)])
print("capital letter F0: %.0f Hz, lower case: %.0f Hz" % (high, low))
assert high > low * 1.5, (high, low)
assert s._params[orpheus.P_PITCH] == 100   # the command does not change the setting
run(["Rate", RateCommand(offset=30), "faster", VolumeCommand(multiplier=0.5), "quieter", IndexCommand(6)])
assert events == [("index", 6), ("done",)]
n_en = len(s._player.audio)
run([LangChangeCommand("de"), "Guten Tag, wie geht es Ihnen?", LangChangeCommand(None), "Hello", IndexCommand(8)])
print("language change:", events, len(s._player.audio))
assert events == [("index", 8), ("done",)]
run([IndexCommand(7)]); print("only index:", events); assert events == [("index", 7), ("done",)]
run(["Café “quoted” — naïve 中文 Łódź ½", IndexCommand(1)]); print("unicode:", events)
assert events == [("index", 1), ("done",)]
run(["   ", IndexCommand(2), "", IndexCommand(3)]); assert events == [("index", 2), ("index", 3), ("done",)]

# 5. settings
for v in s.availableVoices:
    s.voice = v; assert s.voice == v
    for k in s.availableVariants:
        s.variant = k; assert s.variant == k
    run(["Test", IndexCommand(1)]); assert events == [("index", 1), ("done",)], (v, events)
s.voice = "0"
for sid in ["rate", "pitch", "inflection", "volume"]:
    for v in (0, 37, 50, 100):
        setattr(s, sid, v); got = getattr(s, sid)
        assert abs(got - v) <= 1, ("roundtrip", sid, v, got)
for sid, lo, hi in (("wordPause", 0, 1000), ("phrasePause", 0, 2000), ("voicing", 0, 100), ("glottalShape", 0, 100)):
    for v in (lo, (lo + hi) // 3, hi):
        setattr(s, sid, v); assert getattr(s, sid) == v, (sid, v)
    setattr(s, sid, hi + 50); assert getattr(s, sid) == hi
# the whole engine range of rate and pitch
s.rate = 0; assert s._params[orpheus.P_SPEED] == 10
s.rate = 100; assert s._params[orpheus.P_SPEED] == 700
s.pitch = 0; assert s._params[orpheus.P_PITCH] == 50
s.pitch = 100; assert s._params[orpheus.P_PITCH] == 500
s.rate = 50; s.pitch = 50
for sid in ["digits", "punctuation", "symbols", "spellWords", "hyperMode", "altGlottal"]:
    a = len(engine("Hello 123, world @ x."))
    setattr(s, sid, True); assert getattr(s, sid) is True
    b = len(engine("Hello 123, world @ x."))
    setattr(s, sid, False); assert getattr(s, sid) is False
    print("setting", sid, "audio bytes", a, "->", b)
for sid, v in (("rate", 50), ("pitch", 50), ("inflection", 50), ("volume", 100), ("wordPause", 0),
               ("phrasePause", 250), ("voicing", 100), ("glottalShape", 75)):
    setattr(s, sid, v)
assert s._params[orpheus.P_SPEED] == 150 and s._params[orpheus.P_PITCH] == 100 and s._params[orpheus.P_PHRASE_PAUSE] == 250
s.rate = 100
dt = run(["The quick brown fox jumps over the lazy dog. " * 4, IndexCommand(1)])
print("rate 100: %.2fs for %d samples" % (dt, len(s._player.audio) // 2))
s.rate = 50
# sample rates
print("sample rates:", list(s.availableSamplerates))
for r in list(s.availableSamplerates) + ["22050"]:
    s.sampleRate = r; assert s.sampleRate == r
    dt = run(["Sample rate test.", IndexCommand(1)])
    assert s._player.rate == int(r) and events == [("index", 1), ("done",)], (r, events)
    print("rate", r, "Hz: %d samples, %.2fs" % (len(s._player.audio) // 2, dt))
s.sampleRate = "99999"; assert s.sampleRate == "22050"
s.pause(True); s.pause(False)
s.terminate()
dll.orp_close(ref)
print("driver OK")
