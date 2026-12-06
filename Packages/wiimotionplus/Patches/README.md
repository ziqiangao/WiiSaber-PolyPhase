# libogc Motion Plus integration

`libogc-motionplus.patch` carries the Wii Motion Plus detection, activation,
and hot-plug fixes required by this package. It targets libogc commit
`d42482259d452f9e0743224fa4776bd6a24d4d5e`.

Apply and build it with devkitPro installed:

```sh
bash Patches/build-patched-libogc.sh /path/to/libogc
```

The script builds `build-wii-motionplus/wiiuse/libwiiuse.a` in the libogc
checkout and installs a copy to `Patches/lib/wii/libwiiuse.a` in this package.
The package's Wii native metadata adds this directory before stock libogc in
the link search order, so a clean rebuild does not discard the patched archive.
Restart the Polyphase editor after installing the updated build logic, then
rebuild WiiSaber.

An optional second argument overrides the package install directory. Keep the
stock libogc headers and other libraries; the patch changes wiiuse internals,
not the public WPAD API.

The addon polls the shared WPAD state from its gameplay `Tick` callback. The
engine owns `WPAD_Init` and `WPAD_ScanPads`; the addon does not initialize or
scan the controller system itself.
