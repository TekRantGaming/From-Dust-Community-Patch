// Gameplay DLL of 5 Sep 2011 (Steam). The sources use addresses of the 27 Feb 2012 build; this
// table gives their place in the older one. Most of the mouse camera code came with the 2012
// update and has no entry: Dust() returns 0 for it and the patches there are skipped.
#include "common.h"

static const struct { uintptr_t y2012, y2011; } kMap[] = {
    { 0x1000fd00, 0x1000fd00 }, { 0x10013950, 0x100139f0 }, { 0x100149e0, 0x100147f0 }, { 0x10014ae0, 0x100148f0 },
    { 0x10016a30, 0x10016810 }, { 0x1001a580, 0x1001a270 }, { 0x1001a990, 0x1001a680 }, { 0x1001d3d0, 0x1001d1d0 },
    { 0x1001d724, 0x1001d524 }, { 0x1001e3d8, 0x1001e1d8 }, { 0x10021c50, 0x100219f0 }, { 0x10035000, 0x10034920 },
    { 0x1004e0e0, 0x1004d7b0 }, { 0x1004e160, 0x1004d830 }, { 0x10058b90, 0x10057ee0 }, { 0x10058fdf, 0x1005832f },
    { 0x10060160, 0x1005f4b0 }, { 0x10067350, 0x10066580 }, { 0x10077810, 0x10076960 }, { 0x1007c900, 0x1007ba40 },
    { 0x100834f0, 0x100825f0 }, { 0x1008a4ff, 0x100894bf }, { 0x1008b01a, 0x10089fba },
    { 0x10090363, 0x1008f273 }, { 0x1009041f, 0x1008f32f }, { 0x100909b0, 0x1008f8c0 }, { 0x10094505, 0x100933e5 },
    { 0x10096800, 0x10095680 }, { 0x10096cd0, 0x10095b50 }, { 0x10099640, 0x100984a0 }, { 0x100a2350, 0x100a11e0 },
    { 0x100a23d0, 0x100a1260 }, { 0x100a2640, 0x100a14d0 }, { 0x100af040, 0x100adec0 }, { 0x100b0840, 0x100af690 },
    { 0x100b1720, 0x100b0570 }, { 0x100b3960, 0x100b27e0 }, { 0x100b5800, 0x100b4600 }, { 0x100b5860, 0x100b4660 },
    { 0x100b726d, 0x100b62ed }, { 0x100b9f90, 0x100b9370 }, { 0x100ce648, 0x100cde48 }, { 0x100cf37b, 0x100ceb7b },
    { 0x100d7700, 0x100d6f00 }, { 0x100d9882, 0x100d9092 }, { 0x100da323, 0x100d9b33 }, { 0x101074c0, 0x10106d70 },
    { 0x10107f50, 0x10107800 }, { 0x10112390, 0x10111b10 }, { 0x10112460, 0x10111be0 }, { 0x10112714, 0x10111ebf },
    { 0x101128f3, 0x101120bb }, { 0x10112a48, 0x10112210 }, { 0x10114176, 0x10113946 }, { 0x101141a8, 0x10113978 },
    { 0x1011587e, 0x1011504e }, { 0x101173b5, 0x10116b85 }, { 0x10117680, 0x10116e20 }, { 0x10117be6, 0x10117426 },
    { 0x10119740, 0x10118f80 }, { 0x101231f0, 0x10121bc0 },
    { 0x10127b50, 0x101266f0 }, { 0x10127e2c, 0x101269cc }, { 0x10128b35, 0x101276d5 }, { 0x10128d8d, 0x1012792d },
    { 0x1012aaa0, 0x10129640 }, { 0x1012b640, 0x1012a1e0 }, { 0x1012e0d2, 0x1012cc72 }, { 0x1012e607, 0x1012d1a7 },
    { 0x10135190, 0x10133d30 }, { 0x1013bc60, 0x1013a8a0 }, { 0x10142010, 0x10140db0 }, { 0x10144090, 0x10142e30 },
    { 0x10155524, 0x10154524 }, { 0x10155858, 0x10154850 }, { 0x1015a968, 0x10159970 }, { 0x1017a89c, 0x1017989c },
    { 0x10180a54, 0x1017fa54 }, { 0x10180a58, 0x1017fa58 }, { 0x1018d5d0, 0x1018c5d0 }, { 0x1019aec0, 0x10199ec0 },
    { 0x1019aed8, 0x10199ed8 },
};

uintptr_t Dust(uintptr_t va) {
    if (!g_dust) return 0;
    if (!g_dust2011) return g_dust + (va - 0x10000000);
    int lo = 0, hi = sizeof kMap / sizeof *kMap;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (kMap[mid].y2012 < va) lo = mid + 1;
        else hi = mid;
    }
    if (lo < (int)(sizeof kMap / sizeof *kMap) && kMap[lo].y2012 == va) return g_dust + (kMap[lo].y2011 - 0x10000000);
    static uintptr_t told[32];
    static int n;
    bool seen = false;
    for (int i = 0; i < n; i++) seen |= told[i] == va;
    if (!seen && n < 32) {
        told[n++] = va;
        Log("[dust] %08x is not in the 2011 build", (unsigned)va);
    }
    return 0;
}
