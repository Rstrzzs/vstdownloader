# name=BIT HOP Tempo Bridge
"""BIT HOP MIDI controller for FL Studio. No file, network, thread or transport manipulation."""
import math
import time

import device
import general
import mixer
import transport

MAGIC = bytes((0xF0, 0x7D, 0x42, 0x48, 1))
HELLO, SET, RESTORE, RELEASE = 1, 2, 3, 4
OK, UNSUPPORTED, STALE, RUNNING, CONSENT, VALUE, VERIFY, BUSY = range(8)
LEASE_SECONDS = 300
# Invalidated clients are retained briefly to reject late packets from a previous project.
_retired = {}
_owner = _sequence = 0
_seen = 0.0
_restore = None
_loading = False


def _le(value, width):
    return bytes((value >> (7 * i)) & 127 for i in range(width))


def _number(data):
    return sum(value << (7 * i) for i, value in enumerate(data))


def _ticks(bpm):
    if not math.isfinite(bpm) or not 20 <= bpm <= 400:
        return 0
    return int(math.floor(bpm * 10.0 + 0.5))


def _reset():
    global _owner, _sequence, _seen, _restore
    if _owner:
        _retired[_owner] = time.monotonic() + LEASE_SECONDS
        # This is a local exclusive virtual MIDI connection, not a network service.
        if len(_retired) > 64:
            del _retired[min(_retired, key=_retired.get)]
    _owner = _sequence = 0
    _seen = 0.0
    _restore = None


def OnInit():
    global _loading
    _reset()
    _loading = False


def OnDeInit():
    _reset()


def OnProjectLoad(status):
    global _loading
    _reset()
    # API PL_Start=0; PL_LoadOk=100. No setters during loading.
    _loading = status != 100


def _reply(op, sid, seq, before, actual, status):
    payload = (MAGIC + bytes((op + 64,)) + _le(sid, 3) + _le(seq, 2) +
               _le(before, 2) + _le(actual, 2) + bytes((status, 0xF7)))
    device.midiOutSysex(payload)


def _handle(data):
    global _seen, _owner, _sequence, _restore
    if (len(data) != 17 or data[:5] != MAGIC or data[-1] != 0xF7 or
            any(b > 127 for b in data[5:-1])):
        return
    op = data[5]
    sid, seq = _number(data[6:9]), _number(data[9:11])
    expected, want, flags = _number(data[11:13]), _number(data[13:15]), data[15]
    if op not in (HELLO, SET, RESTORE, RELEASE) or not sid or not seq:
        return

    if op == RELEASE:
        if sid == _owner and seq > _sequence and not (expected or want or flags):
            _reset()
        return  # one-way; never call a host setter
    if not device.isAssigned():
        return
    before = 0
    def reply(status, actual=None):
        _reply(op, sid, seq, before, before if actual is None else actual, status)

    now = time.monotonic()
    if _owner and now - _seen >= LEASE_SECONDS:
        _reset()
    for old in tuple(_retired):
        if _retired[old] <= now:
            del _retired[old]
    if _loading or sid in _retired:
        return reply(STALE)
    if (general.getVersion() < 38 or not callable(getattr(mixer, "setCurrentTempo", None))):
        return reply(UNSUPPORTED)
    old_bpm = float(mixer.getCurrentTempo())
    before = _ticks(old_bpm)
    if not before:
        return reply(VALUE)
    if op == HELLO:
        if flags or want or expected:
            return reply(VALUE)
        if _owner and _owner != sid:
            return reply(BUSY)
        if _owner and seq <= _sequence:
            return reply(STALE)
        _owner, _sequence, _seen = sid, seq, now
        return reply(OK)
    if sid != _owner or seq <= _sequence:
        return reply(STALE)
    # Consume even rejected writes: they may not be replayed later when playback stops.
    _sequence, _seen = seq, now
    if flags != 1:
        return reply(CONSENT)
    if not general.safeToEdit() or transport.isPlaying() or transport.isRecording():
        return reply(RUNNING)
    if before != expected:
        _restore = None
        return reply(VALUE)
    if op == SET:
        if not 200 <= want <= 4000:
            return reply(VALUE)
        requested_bpm = want / 10.0
    else:
        if (_restore is None or abs(old_bpm - _restore[1]) > 0.0006 or
                want not in (0, _ticks(_restore[0]))):
            _restore = None
            return reply(VERIFY)
        requested_bpm = _restore[0]
    # Do not destroy a previous undo on an already-matching SET.
    if abs(old_bpm - requested_bpm) < 0.0006:
        if op == RESTORE:
            _restore = None
        return reply(OK)
    _restore = None
    try:
        # Default asInt=False means float BPM in both directions.
        mixer.setCurrentTempo(requested_bpm)
        observed = float(mixer.getCurrentTempo())
    except Exception:
        return reply(VERIFY, 0)
    actual = _ticks(observed)
    if not actual or abs(observed - requested_bpm) > 0.0011:
        return reply(VERIFY, actual)
    if op == SET:
        _restore = (old_bpm, observed)
    return reply(OK, actual)


def OnSysEx(event):
    try:
        data = bytes(event.sysex)
        if data[:4] != MAGIC[:4]:
            return
        event.handled = True
        _handle(data)
    except Exception as error:
        # Unsupported devices/host exceptions fail closed, never report success.
        print("BIT HOP bridge error:", type(error).__name__)
