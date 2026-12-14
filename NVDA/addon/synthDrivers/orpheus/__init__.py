# Orpheus synthesizer driver for NVDA.
# Speech engine: portable C89 reimplementation of Dolphin Orpheus 1.06,
# loaded from lib/orpheus32.dll (32-bit NVDA) or lib/orpheus64.dll (64-bit
# NVDA).  The language files (LANGUAGE) and sound effects (SFX) are in the
# lib folder next to the DLLs.
# Compatible with NVDA 2023.1 (Python 3.7, 32-bit) through 2026.x (Python 3.13, 64-bit).

import ctypes
import os
import queue
import threading
import unicodedata
from collections import OrderedDict

import config
import nvwave
from logHandler import log
from synthDriverHandler import SynthDriver as BaseSynthDriver, VoiceInfo, synthIndexReached, synthDoneSpeaking
from speech.commands import (
	IndexCommand,
	CharacterModeCommand,
	BreakCommand,
	PitchCommand,
	RateCommand,
	VolumeCommand,
	LangChangeCommand,
)

try:
	from autoSettingsUtils.driverSetting import DriverSetting, NumericDriverSetting, BooleanDriverSetting
	from autoSettingsUtils.utils import StringParameterInfo
except ImportError:  # older NVDA
	from driverHandler import DriverSetting, NumericDriverSetting, BooleanDriverSetting, StringParameterInfo

try:
	import addonHandler
	addonHandler.initTranslation()
except Exception:
	pass
try:
	_
except NameError:
	def _(s):
		return s

# Sample rates offered.  11025 and 22050 Hz are the rates of the original
# (and of its sound effects); there the output is identical to the original.
# The engine also works at 16000 and 32000 Hz (it keeps the rate in 16 bits,
# and below 11025 Hz its filters become unstable).
SAMPLE_RATES = ("11025", "16000", "22050", "32000")
DEFAULT_SAMPLE_RATE = "22050"

# engine parameters (ORP_P_* in orpheus.h)
P_SPEED = 0          # 10 .. 700, default 150
P_PITCH = 1          # 50 .. 500, default 100
P_PROSODY = 2        # 0 .. 100, default 50
P_SPELLING = 3       # bit mask, see SPELL_*
P_WORD_PAUSE = 5     # 0 .. 1000 ms
P_PHRASE_PAUSE = 6   # 0 .. 2000 ms, default 250
P_VOICING = 7        # 0 .. 100, default 100
P_VOCAL_TRACT = 8    # 0 .. 7
P_VOLUME = 9         # 0 .. 100
P_LANGUAGE = 13      # index in the installed language list
P_HYPERMODE = 15     # 0 / 1
P_GLOTTAL_MS = 16    # 0 .. 100, default 75
P_GLOTTAL_SEL = 17   # 0 / 1
P_INDEX = 18         # index mark

SPELL_LETTERS = 1        # spell words letter by letter
SPELL_DIGITS = 2         # numbers digit by digit
SPELL_PUNCTUATION = 4    # speak spaces and all punctuation
SPELL_SYMBOLS = 8        # speak symbols such as - @ #

MARK_INDEX = 2           # mark type of an index mark
MAX_MARKS = 60000        # index mark values per utterance (the engine keeps 16 bits)


class OrpCommand(ctypes.Structure):
	_fields_ = [
		("pos", ctypes.c_ulong),
		("reserved", ctypes.c_ulong),
		("param", ctypes.c_ulong),
		("value", ctypes.c_long),
	]


OUTPUT_CALLBACK = ctypes.CFUNCTYPE(
	None, ctypes.c_void_p, ctypes.POINTER(ctypes.c_short), ctypes.c_ulong,
	ctypes.POINTER(ctypes.c_ulong), ctypes.c_ulong)

_LIB_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "lib")
_dll = None


def _loadDll():
	global _dll
	if _dll is not None:
		return _dll
	name = "orpheus64.dll" if ctypes.sizeof(ctypes.c_void_p) == 8 else "orpheus32.dll"
	dll = ctypes.CDLL(os.path.join(_LIB_DIR, name))
	vp = ctypes.c_void_p
	dll.orp_open_dir.restype = vp
	dll.orp_open_dir.argtypes = [ctypes.c_char_p, ctypes.c_long, OUTPUT_CALLBACK, vp]
	dll.orp_close.restype = None
	dll.orp_close.argtypes = [vp]
	dll.orp_speak.restype = ctypes.c_int
	dll.orp_speak.argtypes = [vp, ctypes.POINTER(OrpCommand), ctypes.c_ulong, ctypes.POINTER(ctypes.c_ushort), ctypes.c_ulong]
	dll.orp_mute.restype = ctypes.c_int
	dll.orp_mute.argtypes = [vp]
	dll.orp_tick.restype = ctypes.c_int
	dll.orp_tick.argtypes = [vp]
	dll.orp_language_count.restype = ctypes.c_int
	dll.orp_language_count.argtypes = [vp]
	dll.orp_language_name.restype = ctypes.c_char_p
	dll.orp_language_name.argtypes = [vp, ctypes.c_int]
	dll.orp_language_id.restype = ctypes.c_long
	dll.orp_language_id.argtypes = [vp, ctypes.c_int]
	dll.orp_vocal_tracts.restype = ctypes.c_int
	dll.orp_vocal_tracts.argtypes = [vp, ctypes.c_int]
	_dll = dll
	return dll


def _ansiPath(path):
	"""The engine opens its files with the C runtime's fopen, which takes an
	ANSI path.  Use the short (8.3) form for paths the ANSI code page cannot
	represent."""
	try:
		return path.encode("mbcs")
	except (UnicodeEncodeError, LookupError):
		pass
	try:
		buf = ctypes.create_unicode_buffer(32768)
		if ctypes.windll.kernel32.GetShortPathNameW(path, buf, 32768):
			return buf.value.encode("mbcs", "replace")
	except Exception:
		pass
	return path.encode("utf-8")


def _playerKwargs():
	# NVDA up to 2024.x: device in config.conf["speech"]; 2025.1 and later use the
	# configured device when none is given.
	try:
		return {"outputDevice": config.conf["speech"]["outputDevice"]}
	except Exception:
		return {}


# telephone country code of the language file -> NVDA language
_LANGUAGES = {
	1: "en_US", 31: "nl", 33: "fr", 34: "es", 39: "it", 44: "en_GB",
	46: "sv", 47: "nb", 49: "de", 52: "es_MX", 358: "fi",
}

# characters the character tables do not contain, mapped to ones they do
_PUNCT_MAP = {
	"‘": "'", "’": "'", "‚": "'", "‛": "'", "′": "'",
	"“": '"', "”": '"', "„": '"', "″": '"', "«": '"', "»": '"',
	"‐": "-", "‑": "-", "‒": "-", "–": "-", "—": " - ", "―": " - ", "−": "-",
	"…": "...", " ": " ", " ": " ", " ": " ", " ": " ", " ": " ", " ": " ",
	"​": "", "‎": "", "‏": "", "﻿": "",
	"•": " ", "·": " ", "●": " ",
}


def _encodeText(text):
	"""Unicode -> the 16-bit character codes the engine reads (Latin-1 range
	plus a few; other letters lose their accents, anything else becomes a space)."""
	out = []
	for ch in text:
		if ch in _PUNCT_MAP:
			out.extend(ord(c) for c in _PUNCT_MAP[ch])
			continue
		o = ord(ch)
		if o in (9, 10, 13):
			out.append(o)
		elif o < 0x20 or 0x7f <= o < 0xa0:
			out.append(0x20)
		elif o < 0x100 or o == 0x178:
			out.append(o)
		else:
			base = [ord(c) for c in unicodedata.normalize("NFKD", ch) if 0x20 <= ord(c) < 0x100]
			out.extend(base if base else [0x20])
	return out


# ---------------------------------------------------------------------------
# value mappings between NVDA percentages and engine units

def _clamp(v, lo, hi):
	return lo if v < lo else hi if v > hi else v


def _piecewise(p, lo, mid, hi):
	"""0 -> lo, 50 -> mid (the engine default), 100 -> hi"""
	p = _clamp(p, 0, 100)
	if p <= 50:
		return int(round(lo + (mid - lo) * p / 50.0))
	return int(round(mid + (hi - mid) * (p - 50) / 50.0))


def _unPiecewise(v, lo, mid, hi):
	if v <= mid:
		return _clamp(int(round(50.0 * (v - lo) / (mid - lo))), 0, 100)
	return _clamp(int(round(50 + 50.0 * (v - mid) / (hi - mid))), 0, 100)


# NVDA's rate and pitch are percentages; they cover the whole engine range,
# with 50 % at the engine default.
SPEED_RANGE = (10, 150, 700)
PITCH_RANGE = (50, 100, 500)


def _rateToSpeed(p):
	return _piecewise(p, *SPEED_RANGE)


def _pitchToEngine(p):
	return _piecewise(p, *PITCH_RANGE)


# numeric custom settings in engine units:
# id -> (engine param, label, min, max, default, normal step, large step)
_NUMERIC = OrderedDict([
	("wordPause", (P_WORD_PAUSE, _("&Word pause (ms)"), 0, 1000, 0, 10, 100)),
	("phrasePause", (P_PHRASE_PAUSE, _("P&hrase pause (ms)"), 0, 2000, 250, 10, 100)),
	("voicing", (P_VOICING, _("Voic&ing"), 0, 100, 100, 1, 10)),
	("glottalShape", (P_GLOTTAL_MS, _("&Glottal pulse shape"), 0, 100, 75, 1, 10)),
])

# boolean custom settings: id -> (label, (param, bit) or param)
_BOOLEAN = OrderedDict([
	("digits", (_("Read numbers as &digits"), (P_SPELLING, SPELL_DIGITS))),
	("punctuation", (_("Speak spaces and all p&unctuation"), (P_SPELLING, SPELL_PUNCTUATION))),
	("symbols", (_("Speak s&ymbols"), (P_SPELLING, SPELL_SYMBOLS))),
	("spellWords", (_("Spell all &words"), (P_SPELLING, SPELL_LETTERS))),
	("hyperMode", (_("H&yper mode"), (P_HYPERMODE, 1))),
	("altGlottal", (_("&Alternative glottal source"), (P_GLOTTAL_SEL, 1))),
])


def _numericAccessors(sid):
	param, _label, lo, hi, _default, _n, _l = _NUMERIC[sid]

	def get(self):
		return self._params[param]

	def set(self, value):
		self._params[param] = _clamp(int(value), lo, hi)

	return get, set


def _booleanAccessors(sid):
	_label, (param, bit) = _BOOLEAN[sid]

	def get(self):
		return bool(self._params[param] & bit)

	def set(self, value):
		if value:
			self._params[param] |= bit
		else:
			self._params[param] &= ~bit

	return get, set


class _Utterance(object):
	"""Text spoken with one call of the engine: character codes, engine
	commands at character positions, and the NVDA indexes inside it."""
	def __init__(self):
		self.text = []       # character codes
		self.cmds = []       # (position, param, value)
		self.indexes = []    # NVDA indexes; index mark value i + 1 = indexes[i]
		self.trailing = []   # indexes after the last text
		self.start = {}      # settings at the start (engine param -> value)


class _Reopen(object):
	"""Worker request: reopen the engine and player at another sample rate."""
	def __init__(self, rate):
		self.rate = rate


class _Job(object):
	"""One speak() call: ('utterance', _Utterance), ('index', n) and ('break', ms)."""
	def __init__(self, items, generation):
		self.items = items
		self.generation = generation


class SynthDriver(BaseSynthDriver):
	name = "orpheus"
	# Translators: name of the synthesizer in the synthesizer selection dialog
	description = _("Orpheus")

	supportedSettings = (
		BaseSynthDriver.VoiceSetting(),
		BaseSynthDriver.VariantSetting(),
		BaseSynthDriver.RateSetting(),
		BaseSynthDriver.PitchSetting(),
		BaseSynthDriver.InflectionSetting(),
		BaseSynthDriver.VolumeSetting(),
	) + tuple(
		NumericDriverSetting(
			sid, label, availableInSettingsRing=True, defaultVal=default,
			minVal=lo, maxVal=hi, minStep=1, normalStep=normal, largeStep=large)
		for sid, (_p, label, lo, hi, default, normal, large) in _NUMERIC.items()
	) + tuple(
		BooleanDriverSetting(sid, label, availableInSettingsRing=True, defaultVal=False)
		for sid, (label, _pb) in _BOOLEAN.items()
	) + (
		# Translators: combo box in the voice settings panel
		DriverSetting("sampleRate", _("&Sample rate"), availableInSettingsRing=True, defaultVal=DEFAULT_SAMPLE_RATE),
	)
	supportedCommands = {
		IndexCommand,
		CharacterModeCommand,
		BreakCommand,
		PitchCommand,
		RateCommand,
		VolumeCommand,
		LangChangeCommand,
	}
	supportedNotifications = {synthIndexReached, synthDoneSpeaking}

	@classmethod
	def check(cls):
		try:
			_loadDll()
			return os.path.isdir(os.path.join(_LIB_DIR, "LANGUAGE")) or os.path.isdir(os.path.join(_LIB_DIR, "language"))
		except Exception:
			log.debugWarning("Orpheus engine DLL could not be loaded", exc_info=True)
			return False

	def __init__(self):
		super(SynthDriver, self).__init__()
		self._dll = _loadDll()
		self._callback = OUTPUT_CALLBACK(self._onOutput)   # keep a reference
		self._sampleRate = DEFAULT_SAMPLE_RATE   # rate of the open engine (worker thread)
		self._requestedRate = DEFAULT_SAMPLE_RATE
		self._engine = self._dll.orp_open_dir(_ansiPath(_LIB_DIR), int(self._sampleRate), self._callback, None)
		if not self._engine:
			raise RuntimeError("Orpheus: no language files found in %s" % _LIB_DIR)
		self._voices = OrderedDict()
		self._tracts = {}
		for i in range(self._dll.orp_language_count(self._engine)):
			name = (self._dll.orp_language_name(self._engine, i) or b"").decode("latin-1")
			lid = self._dll.orp_language_id(self._engine, i)
			self._voices[str(i)] = VoiceInfo(str(i), name or str(lid), _LANGUAGES.get(lid))
			mask = self._dll.orp_vocal_tracts(self._engine, i) or 1
			self._tracts[str(i)] = [k for k in range(8) if mask & (1 << k)]
		# engine values of the settings, sent with every utterance
		self._params = {
			P_SPEED: 150, P_PITCH: 100, P_PROSODY: 50, P_SPELLING: 0, P_WORD_PAUSE: 0,
			P_PHRASE_PAUSE: 250, P_VOICING: 100, P_VOCAL_TRACT: 0, P_VOLUME: 100,
			P_LANGUAGE: 0, P_HYPERMODE: 0, P_GLOTTAL_MS: 75, P_GLOTTAL_SEL: 0,
		}
		self._rate = 50
		self._pitch = 50
		self._generation = 0                     # incremented by cancel()
		self._job = None
		self._pending = None                     # last audio block not yet fed
		self._marks = []                         # NVDA indexes of the utterance
		self._marksDone = 0
		self._player = self._newPlayer(self._sampleRate)
		self._queue = queue.Queue()
		self._thread = threading.Thread(target=self._worker, name="Orpheus speech")
		self._thread.daemon = True
		self._thread.start()

	def terminate(self):
		self.cancel()
		self._queue.put(None)
		self._thread.join(5)
		try:
			self._player.close()
		except Exception:
			pass
		if not self._thread.is_alive() and self._engine:
			self._dll.orp_close(self._engine)
			self._engine = None
		super(SynthDriver, self).terminate()

	@staticmethod
	def _newPlayer(rate):
		return nvwave.WavePlayer(channels=1, samplesPerSec=int(rate), bitsPerSample=16, **_playerKwargs())

	# ------------------------------------------------------------------
	# speech

	def _languageIndex(self, lang):
		"""voice index for an NVDA language code, or None"""
		if not lang:
			return None
		lang = lang.replace("-", "_").lower()
		best = None
		for vid, info in self._voices.items():
			code = (info.language or "").lower()
			if code == lang:
				return int(vid)
			if best is None and code.split("_")[0] == lang.split("_")[0]:
				best = int(vid)
		return best

	def speak(self, speechSequence):
		# params: the settings in force at the current point of the sequence.
		# An utterance starts with the settings in force at its first text;
		# changes inside it become engine commands at their text position.
		params = dict(self._params)
		spelling = params[P_SPELLING]
		voice = params[P_LANGUAGE]
		items = []
		utt = None

		def close():
			if utt is None:
				return
			n = len(utt.text)
			# The engine attaches commands at or past the end of the text to the
			# last character, so a change after the last text (e.g. the pitch
			# reset after a capital letter) would apply to the text before it.
			# It only matters for later text, which gets it from params.
			utt.cmds = [c for c in utt.cmds if c[0] < n]
			items.append(("utterance", utt, utt.start))
			items.extend(("index", i) for i in utt.trailing)

		for item in speechSequence:
			if isinstance(item, str):
				codes = _encodeText(item)
				if not any(c > 0x20 for c in codes):
					continue
				if utt is not None and len(utt.indexes) + len(utt.trailing) > MAX_MARKS:
					close()
					utt = None
				if utt is None:
					utt = _Utterance()
					utt.start = dict(params)
				if utt.text:
					utt.text.append(0x20)
				# indexes so far become index marks before this text
				for i in utt.trailing:
					utt.indexes.append(i)
					utt.cmds.append((len(utt.text), P_INDEX, len(utt.indexes)))
				utt.trailing = []
				utt.text.extend(codes)
			elif isinstance(item, IndexCommand):
				if utt is None:
					items.append(("index", item.index))
				else:
					utt.trailing.append(item.index)
			elif isinstance(item, BreakCommand):
				close()
				utt = None
				items.append(("break", item.time))
			else:
				if isinstance(item, CharacterModeCommand):
					cmd = (P_SPELLING, (spelling | SPELL_LETTERS) if item.state else spelling)
				elif isinstance(item, PitchCommand):
					cmd = (P_PITCH, _pitchToEngine(item.newValue))
				elif isinstance(item, RateCommand):
					cmd = (P_SPEED, _rateToSpeed(item.newValue))
				elif isinstance(item, VolumeCommand):
					cmd = (P_VOLUME, _clamp(int(round(item.newValue)), 0, 100))
				elif isinstance(item, LangChangeCommand):
					k = self._languageIndex(item.lang)
					cmd = (P_LANGUAGE, voice if k is None else k)
				else:
					continue
				params[cmd[0]] = cmd[1]
				if utt is not None:
					utt.cmds.append((len(utt.text), cmd[0], cmd[1]))
		close()
		self._queue.put(_Job(items, self._generation))

	def cancel(self):
		self._generation += 1
		# drop jobs that have not started
		try:
			while True:
				job = self._queue.get_nowait()
				if job is None:
					self._queue.put(None)
					break
		except queue.Empty:
			pass
		self._player.stop()

	def pause(self, switch):
		self._player.pause(switch)

	# ------------------------------------------------------------------
	# worker thread

	def _cancelled(self, job):
		return job.generation != self._generation

	def _notifyIndex(self, index):
		return lambda: synthIndexReached.notify(synth=self, index=index)

	def _feedPending(self, onDone=None):
		data = self._pending
		self._pending = None
		if data is None:
			if onDone is None:
				return
			data = b"\0\0"            # one silent sample to carry the callback
		if not self._cancelled(self._job):
			self._player.feed(data, onDone=onDone)

	def _hold(self, data):
		"""keep one block back, so an index can be attached to its end"""
		self._feedPending()
		self._pending = data

	def _reachIndexes(self, upto):
		"""indexes 0 .. upto - 1 of the utterance are reached here"""
		while self._marksDone < upto:
			self._feedPending(onDone=self._notifyIndex(self._marks[self._marksDone]))
			self._marksDone += 1

	def _onOutput(self, ctx, pcm, n, marks, nmarks):
		try:
			if not n or self._job is None or self._cancelled(self._job):
				# marks without audio (start of speech, an index mark sent
				# ahead while the engine was idle) are not positions in the audio
				return
			data = ctypes.string_at(pcm, n * 2)
			cuts = []
			for k in range(nmarks):
				if marks[4 * k] == MARK_INDEX:
					cuts.append((min(marks[4 * k + 2], n), marks[4 * k + 1]))
			done = 0
			for pos, value in sorted(cuts, key=lambda c: c[0]):
				if pos > done:
					self._hold(data[2 * done:2 * pos])
					done = pos
				# an index mark covers its own index and any earlier ones the
				# engine merged into it
				if 1 <= value <= len(self._marks):
					self._reachIndexes(value)
			if done < n:
				self._hold(data[2 * done:])
		except Exception:
			log.error("Orpheus output", exc_info=True)

	def _speakUtterance(self, job, utt, params):
		cmds = [(0, p, v) for p, v in sorted(params.items())] + utt.cmds
		arr = (OrpCommand * len(cmds))()
		for k, (pos, p, v) in enumerate(cmds):
			arr[k].pos, arr[k].reserved, arr[k].param, arr[k].value = pos, 0, p, v
		text = (ctypes.c_ushort * len(utt.text))(*utt.text)
		self._marks = utt.indexes
		self._marksDone = 0
		rc = self._dll.orp_speak(self._engine, arr, len(cmds), text, len(utt.text))
		if rc:
			log.debugWarning("Orpheus: speak failed (%d)" % rc)
		else:
			while not self._cancelled(job) and self._dll.orp_tick(self._engine):
				pass
		if self._cancelled(job):
			self._dll.orp_mute(self._engine)
			return
		# indexes the engine did not report must still be, or say all stops
		self._reachIndexes(len(self._marks))

	def _worker(self):
		while True:
			job = self._queue.get()
			if job is None:
				break
			if isinstance(job, _Reopen):
				self._reopen(job.rate)
				continue
			self._job = job
			self._pending = None
			try:
				for item in job.items:
					if self._cancelled(job):
						break
					kind = item[0]
					if kind == "utterance":
						self._speakUtterance(job, item[1], item[2])
					elif kind == "index":
						self._feedPending(onDone=self._notifyIndex(item[1]))
					elif kind == "break":
						self._feedPending()
						self._pending = b"\0\0" * int(int(self._sampleRate) * item[1] / 1000)
				if not self._cancelled(job):
					self._feedPending()
					self._player.idle()
				self._pending = None
				if not self._cancelled(job):
					synthDoneSpeaking.notify(synth=self)
			except Exception:
				log.error("Orpheus speech thread", exc_info=True)

	# ------------------------------------------------------------------
	# settings

	def _reopen(self, rate):
		"""worker thread: open the engine and the player at another sample rate"""
		try:
			engine = self._dll.orp_open_dir(_ansiPath(_LIB_DIR), int(rate), self._callback, None)
			if not engine:
				log.error("Orpheus: cannot open the engine at %s Hz" % rate)
				return
			player = self._newPlayer(rate)
		except Exception:
			log.error("Orpheus: changing the sample rate", exc_info=True)
			return
		old, oldPlayer = self._engine, self._player
		self._engine, self._player = engine, player
		self._sampleRate = rate
		self._dll.orp_close(old)
		try:
			oldPlayer.close()
		except Exception:
			pass

	def _get_availableSamplerates(self):
		# Translators: a sample rate in the voice settings
		return OrderedDict((r, StringParameterInfo(r, _("{rate} Hz").format(rate=r))) for r in SAMPLE_RATES)

	def _get_sampleRate(self):
		return self._requestedRate

	def _set_sampleRate(self, value):
		value = str(value)
		if value not in SAMPLE_RATES or value == self._requestedRate:
			return
		self._requestedRate = value
		self.cancel()
		self._queue.put(_Reopen(value))

	def _getAvailableVoices(self):
		return self._voices

	def _get_voice(self):
		return str(self._params[P_LANGUAGE])

	def _set_voice(self, value):
		if value not in self._voices:
			value = "0"
		self._params[P_LANGUAGE] = int(value)
		if self._params[P_VOCAL_TRACT] not in self._tracts[value]:
			self._params[P_VOCAL_TRACT] = 0

	def _get_availableVariants(self):
		tracts = self._tracts.get(self._get_voice(), [0])
		# Translators: name of a voice variant (one of the vocal tracts of a language)
		return OrderedDict((str(k), VoiceInfo(str(k), _("Vocal tract {n}").format(n=k + 1))) for k in tracts)

	def _get_variant(self):
		return str(self._params[P_VOCAL_TRACT])

	def _set_variant(self, value):
		try:
			k = int(value)
		except (TypeError, ValueError):
			k = 0
		self._params[P_VOCAL_TRACT] = k if k in self._tracts.get(self._get_voice(), [0]) else 0

	def _get_rate(self):
		return self._rate

	def _set_rate(self, value):
		self._rate = _clamp(int(value), 0, 100)
		self._params[P_SPEED] = _rateToSpeed(self._rate)

	def _get_pitch(self):
		return self._pitch

	def _set_pitch(self, value):
		self._pitch = _clamp(int(value), 0, 100)
		self._params[P_PITCH] = _pitchToEngine(self._pitch)

	def _get_inflection(self):
		return self._params[P_PROSODY]

	def _set_inflection(self, value):
		self._params[P_PROSODY] = _clamp(int(value), 0, 100)

	def _get_volume(self):
		return self._params[P_VOLUME]

	def _set_volume(self, value):
		self._params[P_VOLUME] = _clamp(int(value), 0, 100)

	# custom settings
	_get_wordPause, _set_wordPause = _numericAccessors("wordPause")
	_get_phrasePause, _set_phrasePause = _numericAccessors("phrasePause")
	_get_voicing, _set_voicing = _numericAccessors("voicing")
	_get_glottalShape, _set_glottalShape = _numericAccessors("glottalShape")
	_get_digits, _set_digits = _booleanAccessors("digits")
	_get_punctuation, _set_punctuation = _booleanAccessors("punctuation")
	_get_symbols, _set_symbols = _booleanAccessors("symbols")
	_get_spellWords, _set_spellWords = _booleanAccessors("spellWords")
	_get_hyperMode, _set_hyperMode = _booleanAccessors("hyperMode")
	_get_altGlottal, _set_altGlottal = _booleanAccessors("altGlottal")
