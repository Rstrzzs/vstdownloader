"""Load the production PE in a disposable Windows process; this is not an FL Studio test."""
import ctypes
import os
import pathlib
import sys

def main():
    if os.name != "nt" or ctypes.sizeof(ctypes.c_void_p) != 8:
        raise SystemExit("Required: native Windows x64 Python")
    module_path = pathlib.Path(sys.argv[1]).resolve(strict=True)
    lib = ctypes.CDLL(str(module_path))
    # Windows VST3 modules expose InitDll, GetPluginFactory, ExitDll.
    init, factory, leave = lib.InitDll, lib.GetPluginFactory, lib.ExitDll
    init.argtypes = factory.argtypes = leave.argtypes = []
    init.restype = leave.restype = ctypes.c_bool
    factory.restype = ctypes.c_void_p
    if not init():
        raise SystemExit("VST3 InitDll returned false")
    try:
        handle = factory()
        if not handle:
            raise SystemExit("VST3 GetPluginFactory returned null")
        # FUnknown's first three methods are queryInterface, addRef, release.
        # Release this factory reference before shutdown, just like a host should.
        vtable = ctypes.cast(handle, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
        release_ref = ctypes.WINFUNCTYPE(ctypes.c_uint32, ctypes.c_void_p)(vtable[2])
        release_ref(handle)
        print("Loaded Windows x64 module; InitDll, GetPluginFactory and release succeeded.")
    finally:
        if not leave():
            raise SystemExit("VST3 ExitDll returned false")

if __name__ == "__main__":
    main()
