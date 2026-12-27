"""Minimalne wiazanie BASS/BASSMIDI (ctypes): renderuje MIDI soundfontem do numpy. Sluzy wylacznie narzedziom
pomiarowym (odniesienie dla metryk audio i kalibracja instrumentow), plugin go nie uzywa."""
import ctypes as C, os
import numpy as np

SR = 44100
DECODE, UNICODE, FLOAT, PRESCAN = 0x200000, 0x80000000, 0x100, 0x20000
_lib = None

class FONT(C.Structure):
    _fields_ = [('font', C.c_uint32), ('preset', C.c_int), ('bank', C.c_int)]

def load(dll_dir):
    global _lib
    if _lib: return _lib
    b = C.WinDLL(os.path.join(dll_dir, 'bass.dll')); m = C.WinDLL(os.path.join(dll_dir, 'bassmidi.dll'))
    b.BASS_Init.argtypes = [C.c_int, C.c_uint32, C.c_uint32, C.c_void_p, C.c_void_p]
    b.BASS_ChannelGetData.argtypes = [C.c_uint32, C.c_void_p, C.c_uint32]
    b.BASS_StreamFree.argtypes = [C.c_uint32]
    m.BASS_MIDI_StreamCreateFile.argtypes = [C.c_uint32, C.c_void_p, C.c_uint64, C.c_uint64, C.c_uint32, C.c_uint32]
    m.BASS_MIDI_StreamCreateFile.restype = C.c_uint32
    m.BASS_MIDI_FontInit.argtypes = [C.c_wchar_p, C.c_uint32]; m.BASS_MIDI_FontInit.restype = C.c_uint32
    m.BASS_MIDI_StreamSetFonts.argtypes = [C.c_uint32, C.c_void_p, C.c_uint32]
    b.BASS_ChannelSetAttribute.argtypes = [C.c_uint32, C.c_uint32, C.c_float]
    if not b.BASS_Init(0, SR, 0, None, None) and b.BASS_ErrorGetCode() != 14:
        raise OSError('BASS_Init %d' % b.BASS_ErrorGetCode())
    _lib = (b, m); return _lib

def render(dll_dir, sf2, midi, seconds, start=0.0):
    """midi: sciezka albo bytes. Zwraca mono float32."""
    b, m = load(dll_dir)
    font = m.BASS_MIDI_FontInit(sf2, UNICODE)
    if not font: raise OSError('FontInit %d' % b.BASS_ErrorGetCode())
    fl = (DECODE | FLOAT | 0x800 | 0x1000) & 0xFFFFFFFF  # 0x800/0x1000: bez poglosu/chorusu
    if isinstance(midi, bytes):
        buf = C.create_string_buffer(midi, len(midi))
        h = m.BASS_MIDI_StreamCreateFile(1, buf, 0, len(midi), DECODE | FLOAT | 0x800, SR)
    else:
        buf = C.create_unicode_buffer(midi)
        h = m.BASS_MIDI_StreamCreateFile(0, buf, 0, 0, DECODE | FLOAT | 0x800 | UNICODE, SR)
    if not h: raise OSError('StreamCreateFile %d' % b.BASS_ErrorGetCode())
    f = FONT(font, -1, 0); m.BASS_MIDI_StreamSetFonts(h, C.byref(f), 1)
    b.BASS_ChannelSetAttribute(h, 0x12003, 256.0)  # BASS_ATTRIB_MIDI_VOICES
    out, need = [], int((start + seconds) * SR) * 8
    while need > 0:
        n = min(need, 1 << 20); a = np.empty(n // 4, np.float32)
        g = b.BASS_ChannelGetData(h, a.ctypes.data, n | 0x40000000)
        if g == 0xFFFFFFFF or g <= 0: break
        out.append(a[:g // 4]); need -= g
    b.BASS_StreamFree(h)
    x = np.concatenate(out) if out else np.zeros(2, np.float32)
    return x.reshape(-1, 2).mean(1)[int(start * SR):]
