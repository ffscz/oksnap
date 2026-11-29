# Zabalí nápovědu res\help\*.html algoritmem MSZIP (Windows Compression API, cabinet.dll) do *.html.z.
# Exe obsahuje jen zabalené soubory (app.rc 201, 202) a rozbalí je až při F1. Spustit po každé úpravě HTML.
import ctypes
import os
from ctypes import wintypes

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HELP = os.path.join(ROOT, 'res', 'help')
MSZIP = 2

cab = ctypes.WinDLL('cabinet.dll', use_last_error=True)
cab.CreateCompressor.argtypes = [wintypes.DWORD, ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p)]
cab.Compress.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t,
                         ctypes.POINTER(ctypes.c_size_t)]
cab.CreateDecompressor.argtypes = cab.CreateCompressor.argtypes
cab.Decompress.argtypes = cab.Compress.argtypes


def pack(data):
    h = ctypes.c_void_p()
    assert cab.CreateCompressor(MSZIP, None, ctypes.byref(h))
    buf = ctypes.create_string_buffer(len(data) + 65536)
    n = ctypes.c_size_t()
    assert cab.Compress(h, data, len(data), buf, len(buf), ctypes.byref(n)), ctypes.get_last_error()
    cab.CloseCompressor(h)
    out = buf.raw[:n.value]
    # kontrola: rozbalení musí vrátit přesně původní data
    d = ctypes.c_void_p()
    assert cab.CreateDecompressor(MSZIP, None, ctypes.byref(d))
    back = ctypes.create_string_buffer(len(data))
    m = ctypes.c_size_t()
    assert cab.Decompress(d, out, len(out), back, len(back), ctypes.byref(m))
    cab.CloseDecompressor(d)
    assert back.raw[:m.value] == data
    return out


for name in ('napoveda-cs.html', 'help-en.html'):
    data = open(os.path.join(HELP, name), 'rb').read()
    z = pack(data)
    open(os.path.join(HELP, name + '.z'), 'wb').write(z)
    print('%s: %d -> %d B' % (name, len(data), len(z)))
