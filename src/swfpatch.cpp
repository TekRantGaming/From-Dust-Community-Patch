// Adds "Community Patch Settings" to the Help & Options box of the main menu movie
// (map_launcher_16_by_9/16_by_10/4_by_3), "Sandbox" to its Play box, and "Achievements" and "More from
// TRG Studios" to the top-level list (between Memory of the Tribe and Exit game), as the movie is loaded.
// Pure byte work: no game state, so tools/menu/swfpatch_test.cpp can run it on the extracted movies.
//
// The Play box (New story, Challenge mode, Resume the story, Back) gets m_sandbox, a copy of
// m_challenge, below it. Its click sends SelectMenuItem("activate", "m_sandbox") and then opens the
// challenge menu as Challenge mode does; Challenge mode itself also sends "m_challenge_mode", so the
// game side (menu.cpp, freeplay.cpp) knows which list the challenge menu is to show.
//
// The box is a sprite with six buttons (m_display_settings ... m_credits, m_back), one per depth, the
// background at depth 1 and a frame script that wires the buttons. The patch:
//   - stretches the background by one row and moves the rows up by half a row, m_back down by half;
//   - places m_patch_settings, a copy of m_credits, between m_credits and m_back, in every frame where
//     m_credits is placed, moved or removed;
//   - links the focus: m_credits -> m_patch_settings -> m_back;
//   - adds to the frame script a listener that sends PCUIEvents.SelectMenuItem("activate",
//     "m_patch_settings") to the game, as the game's own menu items do (menu.cpp catches it).
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

extern const char* const kPatchButton;
const char* const kPatchButton = "m_patch_settings";
extern const char* const kSandboxButton;
const char* const kSandboxButton = "m_sandbox";
extern const char* const kChallengeButton;
const char* const kChallengeButton = "m_challenge_mode";
extern const char* const kMoreButton;
const char* const kMoreButton = "m_more_trg";
extern const char* const kAchButton;
const char* const kAchButton = "m_achievements";

namespace {

struct Buf {
    uint8_t* p = nullptr;
    size_t n = 0, cap = 0;
    ~Buf() { free(p); }
    void put(const void* d, size_t k) {
        if (n + k > cap) {
            cap = (n + k) * 2 + 256;
            p = (uint8_t*)realloc(p, cap);
        }
        memcpy(p + n, d, k);
        n += k;
    }
    void u8(int v) { uint8_t b = (uint8_t)v; put(&b, 1); }
    void u16(int v) { u8(v & 255); u8(v >> 8 & 255); }
    void u32(uint32_t v) { u16(v & 0xffff); u16(v >> 16); }
    void str(const char* s) { put(s, strlen(s) + 1); }
    void buf(const Buf& b) { put(b.p, b.n); }
};

struct BitR {
    const uint8_t* b;
    size_t pos;   // in bits
    uint32_t u(int k) {
        uint32_t v = 0;
        while (k--) { v = v << 1 | (b[pos >> 3] >> (7 - (pos & 7)) & 1); pos++; }
        return v;
    }
    int32_t s(int k) {
        uint32_t v = u(k);
        return k && v >> (k - 1) & 1 ? (int32_t)(v | ~0u << (k - 1) << 1) : (int32_t)v;
    }
    size_t bytes() const { return (pos + 7) >> 3; }
};

struct BitW {
    Buf& out;
    uint32_t acc = 0;
    int used = 0;
    void u(uint32_t v, int k) {
        while (k--) {
            acc = acc << 1 | (v >> k & 1);
            if (++used == 8) { out.u8(acc); acc = used = 0; }
        }
    }
    void flush() { if (used) { out.u8(acc << (8 - used)); acc = used = 0; } }
};

static int Bits(int32_t v) {   // signed
    int n = 1;
    while (n < 31 && (v < -(1 << (n - 1)) || v >= (1 << (n - 1)))) n++;
    return n;
}

struct Matrix {
    bool scale = false, rotate = false;
    int32_t sx = 65536, sy = 65536, r0 = 0, r1 = 0, tx = 0, ty = 0;
};

static Matrix ReadMatrix(const uint8_t* b, size_t& at) {
    BitR r{ b, at * 8 };
    Matrix m;
    if ((m.scale = r.u(1))) { int n = r.u(5); m.sx = r.s(n); m.sy = r.s(n); }
    if ((m.rotate = r.u(1))) { int n = r.u(5); m.r0 = r.s(n); m.r1 = r.s(n); }
    int n = r.u(5);
    m.tx = r.s(n);
    m.ty = r.s(n);
    at = r.bytes();
    return m;
}

static void WriteMatrix(Buf& o, const Matrix& m) {
    BitW w{ o };
    auto two = [&](int32_t a, int32_t b) {
        int n = Bits(a) > Bits(b) ? Bits(a) : Bits(b);
        w.u(n, 5);
        w.u((uint32_t)a, n);
        w.u((uint32_t)b, n);
    };
    w.u(m.scale, 1);
    if (m.scale) two(m.sx, m.sy);
    w.u(m.rotate, 1);
    if (m.rotate) two(m.r0, m.r1);
    if (!m.tx && !m.ty) w.u(0, 5);
    else two(m.tx, m.ty);
    w.flush();
}

// PlaceObject2, with spans into the source for the parts kept as they are.
struct Place {
    uint8_t flags = 0;
    uint16_t depth = 0, ch = 0, ratio = 0, clipDepth = 0;
    Matrix m;
    const uint8_t* cx = nullptr;
    size_t cxLen = 0;
    const char* name = nullptr;
    const uint8_t* act = nullptr;
    size_t actLen = 0;
};
enum { PF_MOVE = 1, PF_CHAR = 2, PF_MATRIX = 4, PF_CX = 8, PF_RATIO = 16, PF_NAME = 32, PF_CLIP = 64, PF_ACT = 128 };

static bool ReadPlace(const uint8_t* b, size_t len, Place& p) {
    size_t at = 0;
    if (len < 3) return false;
    p.flags = b[at++];
    p.depth = (uint16_t)(b[at] | b[at + 1] << 8); at += 2;
    if (p.flags & PF_CHAR) { p.ch = (uint16_t)(b[at] | b[at + 1] << 8); at += 2; }
    if (p.flags & PF_MATRIX) p.m = ReadMatrix(b, at);
    if (p.flags & PF_CX) {
        BitR r{ b, at * 8 };
        int add = r.u(1), mult = r.u(1), n = r.u(4);
        r.pos += (size_t)n * 4 * (add + mult);
        p.cx = b + at;
        p.cxLen = r.bytes() - at;
        at = r.bytes();
    }
    if (p.flags & PF_RATIO) { p.ratio = (uint16_t)(b[at] | b[at + 1] << 8); at += 2; }
    if (p.flags & PF_NAME) {
        p.name = (const char*)b + at;
        size_t k = strnlen(p.name, len - at);
        if (at + k >= len) return false;
        at += k + 1;
    }
    if (p.flags & PF_CLIP) { p.clipDepth = (uint16_t)(b[at] | b[at + 1] << 8); at += 2; }
    if (p.flags & PF_ACT) { p.act = b + at; p.actLen = len - at; at = len; }
    return at <= len;
}

static void Tag(Buf& o, int code, const Buf& body) {
    if (body.n < 63) o.u16(code << 6 | (int)body.n);
    else { o.u16(code << 6 | 63); o.u32((uint32_t)body.n); }
    o.buf(body);
}

static void WritePlace(Buf& o, const Place& p, const Buf* actions) {
    Buf b;
    uint8_t f = p.flags;
    if (actions) f |= PF_ACT;
    b.u8(f);
    b.u16(p.depth);
    if (f & PF_CHAR) b.u16(p.ch);
    if (f & PF_MATRIX) WriteMatrix(b, p.m);
    if (f & PF_CX) b.put(p.cx, p.cxLen);
    if (f & PF_RATIO) b.u16(p.ratio);
    if (f & PF_NAME) b.str(p.name);
    if (f & PF_CLIP) b.u16(p.clipDepth);
    if (actions) b.buf(*actions);
    else if (f & PF_ACT) b.put(p.act, p.actLen);
    Tag(o, 26, b);
}

// Clip actions with strings of their constant pools replaced (from[i] -> to[i]).
static bool RewriteClipActions(const uint8_t* a, size_t len, const char* const* from, const char* const* to, int n, Buf& out) {
    if (len < 6) return false;
    size_t at = 6;
    out.put(a, 6);                                    // reserved, all event flags
    for (;;) {
        if (at + 4 > len) return false;
        uint32_t flags; memcpy(&flags, a + at, 4);
        if (!flags) { out.u32(0); return at + 4 == len; }
        if (at + 8 > len) return false;
        uint32_t size; memcpy(&size, a + at + 4, 4);
        size_t start = at + 8, end = start + size;
        if (end > len) return false;
        Buf rec;
        size_t q = start;
        if (flags & 0x20000) rec.u8(a[q++]);          // key press code
        while (q < end) {
            uint8_t op = a[q];
            if (op < 0x80) { rec.u8(op); q++; continue; }
            if (q + 3 > end) return false;
            size_t l = a[q + 1] | a[q + 2] << 8, body = q + 3;
            if (body + l > end) return false;
            if (op == 0x88) {
                Buf pool;
                int count = a[body] | a[body + 1] << 8;
                pool.u16(count);
                size_t s = body + 2;
                for (int i = 0; i < count; i++) {
                    const char* str = (const char*)a + s;
                    size_t k = strnlen(str, body + l - s);
                    if (s + k >= body + l) return false;
                    const char* use = str;
                    for (int j = 0; j < n; j++) if (!strcmp(str, from[j])) use = to[j];
                    pool.str(use);
                    s += k + 1;
                }
                rec.u8(op);
                rec.u16((int)pool.n);
                rec.buf(pool);
            } else rec.put(a + q, 3 + l);
            q = body + l;
        }
        out.u32(flags);
        out.u32((uint32_t)rec.n);
        out.buf(rec);
        at = end;
    }
}

// ---- ActionScript ---------------------------------------------------------------------------
struct Asm {
    Buf b;
    void op(int o) { b.u8(o); }
    void push(const char* s) { b.u8(0x96); b.u16((int)strlen(s) + 2); b.u8(0); b.str(s); }
    void pushInt(int32_t v) { b.u8(0x96); b.u16(5); b.u8(7); b.u32((uint32_t)v); }
    void getVar(const char* s) { push(s); op(0x1c); }
    void member(const char* s) { push(s); op(0x4e); }
    void path(const char* const* names, int n) {      // com.ubisoft.dust.pc...
        getVar(names[0]);
        for (int i = 1; i < n; i++) member(names[i]);
    }
};

// SelectMenuItem.Send(action, item), as the game's own menu items
static void SendItem(Asm& a, const char* item) {
    static const char* const select[] = { "com", "ubisoft", "dust", "pc", "PCUIEvents", "SelectMenuItem" };
    a.push("activate");
    a.push(item);
    a.path(select, 6);
    a.push("Send");
    a.pushInt(4);
    a.op(0x2d);                                       // FSCommand2
    a.op(0x17);
}
static void DefFunction(Asm& s, const char* name, const Asm& body) {
    Buf def;
    def.str(name);
    def.u16(0);
    def.u16((int)body.b.n);
    s.op(0x9b);
    s.b.u16((int)def.n);
    s.b.buf(def);
    s.b.buf(body.b);
}
// button.addEventListener(fire.event.Event.ACTIVATE, handler, this)
static void Listen(Asm& s, const char* button, const char* handler) {
    static const char* const activate[] = { "fire", "event", "Event", "ACTIVATE" };
    s.getVar("this");
    s.getVar(handler);
    s.path(activate, 4);
    s.pushInt(3);
    s.getVar(button);
    s.push("addEventListener");
    s.op(0x52);
    s.op(0x17);
}
// button.focusOnLeft = parent.<left>; button.content = label
static void Dress(Asm& s, const char* button, const char* left, const char* label) {
    if (left) {
        s.getVar(button);
        s.push("focusOnLeft");
        s.getVar("parent");
        s.member(left);
        s.op(0x4f);
    }
    s.getVar(button);
    s.push("content");
    s.push(label);
    s.op(0x4f);
}

struct Spec;
static void OptionsScript(const Spec&, Buf& out);
static void PlayScript(const Spec&, Buf& out);
static void MoreScript(const Spec&, Buf& out);
static void AchScript(const Spec&, Buf& out);

// One box and the row added to it.
struct Spec {
    const char* prev;      // the row above `after`: gives the row height
    const char* after;     // the new row goes below this one, a copy of it
    const char* button;    // the new row's name
    const char* label;
    const char* handler;   // a function of the box's frame script that wires the rows
    const char* copyFrom[3];
    const char* copyTo[3];
    int copies;
    void (*script)(const Spec&, Buf&);
    bool list;             // a plain list: no background; the rows below move down a row
};
static const Spec kOptions = { "m_howtoplay", "m_credits", "m_patch_settings", "Community Patch Settings", "onCreditsButtonClick",
                               { "m_howtoplay", "localizationId", "4 4 3" }, { "m_credits", "m_content", "Community Patch Settings" }, 3,
                               OptionsScript };
static const Spec kPlay = { "m_new_story", "m_challenge", "m_sandbox", "Sandbox", "onChallengeButtonClick",
                            { "m_new_story" }, { "m_challenge" }, 1, PlayScript };
static const Spec kMore = { "m_settings", "m_dustpedia", "m_more_trg", "More from TRG Studios", "onDustpediaButtonClick",
                            { "m_settings", "Dustpedia" }, { "m_dustpedia", "More from TRG Studios" }, 2, MoreScript, true };
static const Spec kAchRow = { "m_settings", "m_dustpedia", "m_achievements", "Achievements", "onDustpediaButtonClick",
                              { "m_settings", "Dustpedia" }, { "m_dustpedia", "Achievements" }, 2, AchScript, true };
// The list's rows added (4 more, 8 achievements), and whether the script being made is the last one
// added to the list: that one wraps the list's functions, once for all of them.
static int s_listRows;
static bool s_listLast;

static void OptionsScript(const Spec& sp, Buf& out) {
    Asm body;
    SendItem(body, sp.button);
    Asm s;
    DefFunction(s, "onPatchSettingsClick", body);
    Listen(s, sp.button, "onPatchSettingsClick");
    Dress(s, sp.button, "m_settings", sp.label);
    out.buf(s.b);
}
static void PlayScript(const Spec& sp, Buf& out) {
    Asm sandbox;                                      // function onSandboxClick() { send; onChallengeButtonClick(); }
    SendItem(sandbox, sp.button);
    sandbox.pushInt(0);
    sandbox.push("onChallengeButtonClick");
    sandbox.op(0x3d);                                 // CallFunction
    sandbox.op(0x17);
    Asm challenge;                                    // function onChallengeModeClick() { send; }
    SendItem(challenge, kChallengeButton);
    Asm s;
    DefFunction(s, "onSandboxClick", sandbox);
    DefFunction(s, "onChallengeModeClick", challenge);
    Listen(s, sp.button, "onSandboxClick");
    Listen(s, "m_challenge", "onChallengeModeClick");
    Dress(s, sp.button, "m_play", sp.label);
    out.buf(s.b);
}

// The list turns its other rows off while a box is open (disableMainMenuButtonsForPlay and
// ...ForOptions, and the enable ones): each is wrapped so that the new rows follow m_exit.
//   if (this.<f> != this.__trg_w<i>) { this.__trg_o<i> = this.<f>;
//       this.__trg_w<i> = function () { this.__trg_o<i>(); this.m_more_trg.enable = this.m_exit.enable; ... };
//       this.<f> = this.__trg_w<i>; }
static void ListWrappers(Asm& s);
static void ListRow(const Spec& sp, Buf& out, const char* handler) {
    Asm body;
    SendItem(body, sp.button);
    Asm s;
    DefFunction(s, handler, body);
    Listen(s, sp.button, handler);
    Dress(s, sp.button, nullptr, sp.label);
    if (s_listLast) ListWrappers(s);
    out.buf(s.b);
}
static void MoreScript(const Spec& sp, Buf& out) { ListRow(sp, out, "onMoreFromTrgClick"); }
static void AchScript(const Spec& sp, Buf& out) { ListRow(sp, out, "onAchievementsClick"); }
static void ListWrappers(Asm& s) {
    static const char* const fns[] = { "enableMainMenuButtonsForPlay", "disableMainMenuButtonsForPlay",
                                       "enableMainMenuButtonsForOptions", "disableMainMenuButtonsForOptions" };
    for (int i = 0; i < 4; i++) {
        char o[16], w[16];
        snprintf(o, sizeof o, "__trg_o%d", i);
        snprintf(w, sizeof w, "__trg_w%d", i);
        Asm wrap;                                     // the wrapper's body
        wrap.pushInt(0);
        wrap.getVar("this");
        wrap.push(o);
        wrap.op(0x52);                                // CallMethod
        wrap.op(0x17);
        for (int r = 0; r < 2; r++) {
            if (!(s_listRows & (r ? 8 : 4))) continue;
            wrap.getVar("this");
            wrap.member(r ? kAchButton : kMoreButton);
            wrap.push("enable");
            wrap.getVar("this");
            wrap.member("m_exit");
            wrap.member("enable");
            wrap.op(0x4f);                            // SetMember
        }
        Asm blk;
        blk.getVar("this");                           // this.o = this.f
        blk.push(o);
        blk.getVar("this");
        blk.member(fns[i]);
        blk.op(0x4f);
        blk.getVar("this");                           // this.w = function
        blk.push(w);
        DefFunction(blk, "", wrap);
        blk.op(0x4f);
        blk.getVar("this");                           // this.f = this.w
        blk.push(fns[i]);
        blk.getVar("this");
        blk.member(w);
        blk.op(0x4f);
        s.getVar("this");                             // if (this.f == this.w) skip
        s.member(fns[i]);
        s.getVar("this");
        s.member(w);
        s.op(0x49);                                   // Equals2
        s.op(0x9d);                                   // If
        s.b.u16(2);
        s.b.u16((int)blk.b.n);
        s.b.buf(blk.b);
    }
}

struct TagRef { int code; const uint8_t* body; size_t len; const uint8_t* raw; size_t rawLen; };

static bool NextTag(const uint8_t* b, size_t end, size_t& at, TagRef& t) {
    if (at + 2 > end) return false;
    int h = b[at] | b[at + 1] << 8;
    size_t hl = 2, len = h & 63;
    if (len == 63) {
        if (at + 6 > end) return false;
        len = b[at + 2] | b[at + 3] << 8 | b[at + 4] << 16 | (size_t)b[at + 5] << 24;
        hl = 6;
    }
    if (at + hl + len > end) return false;
    t = { h >> 6, b + at + hl, len, b + at, hl + len };
    at += hl + len;
    return true;
}

static bool Contains(const uint8_t* b, size_t n, const char* s) {
    size_t k = strlen(s);
    for (size_t i = 0; i + k <= n; i++) if (!memcmp(b + i, s, k)) return true;
    return false;
}

// Rebuilds the box sprite's tags. Returns false when the sprite is not the one expected.
static bool PatchSprite(const Spec& sp, const uint8_t* b, size_t len, Buf& out) {
    if (len < 4) return false;
    // 1. the layout. Names: after = the row the new one copies, next = the row below it, prev = above.
    int yOf[256] = {}, depthCredits = -1, depthBack = -1, depthHow = -1, bgDepth = 1;
    const char* nextName = nullptr;
    bool used[256] = {}, named[256] = {}, haveCy = false;
    int32_t cy = 0;
    size_t at = 4;
    TagRef t;
    while (NextTag(b, len, at, t)) {
        if (t.code == 0) break;
        if (t.code != 26) continue;
        Place p;
        if (!ReadPlace(t.body, t.len, p) || p.depth > 255) return false;
        used[p.depth] = true;
        if (p.depth == bgDepth && (p.flags & PF_MATRIX) && !haveCy) { cy = p.m.ty; haveCy = true; }
        if (!p.name || !(p.flags & PF_MATRIX) || named[p.depth]) continue;
        if (!strcmp(p.name, sp.button)) return false;   // already patched
        named[p.depth] = true;
        yOf[p.depth] = p.m.ty;
        if (!strcmp(p.name, sp.after)) depthCredits = p.depth;
        else if (!strcmp(p.name, sp.prev)) depthHow = p.depth;
    }
    if (depthCredits < 1 || depthHow < 1 || (!haveCy && !sp.list)) return false;
    // the row below: the nearest one under `after`
    for (int d = 0; d < 256; d++)
        if (named[d] && yOf[d] > yOf[depthCredits] && (depthBack < 0 || yOf[d] < yOf[depthBack])) depthBack = d;
    if (depthBack < 1) return false;
    {   // its name, from its first placement
        size_t q = 4;
        TagRef r;
        while (!nextName && NextTag(b, len, q, r))
            if (r.code == 26) { Place p; if (ReadPlace(r.body, r.len, p) && p.depth == depthBack && p.name) nextName = p.name; }
        if (!nextName) return false;
    }
    int newDepth = -1;
    for (int d = depthCredits - 1; d > 0; d--) if (!used[d]) { newDepth = d; break; }
    if (newDepth < 0) return false;
    int32_t row = yOf[depthCredits] - yOf[depthHow];               // twips, 44 px
    if (row < 200 || row > 2000) return false;
    int32_t shift[256] = {};
    for (int d = 0; d < 256; d++) if (named[d]) shift[d] = sp.list ? (yOf[d] > yOf[depthCredits] ? row : 0) : yOf[d] > yOf[depthCredits] ? row / 2 : -row / 2;
    const int32_t newOffset = row;                                 // from m_credits, after its shift
    const double stretch = (300.0 * 20 + row) / (300.0 * 20);      // Background_Main is 300 high

    // 2. the tags
    const char* const toCredits[] = { nextName }, *const toCreditsNew[] = { sp.button };
    const char* const toBack[] = { sp.after }, *const toBackNew[] = { sp.button };
    out.put(b, 4);                                                  // id, frame count
    at = 4;
    bool script = false;
    int clones = 0;
    while (NextTag(b, len, at, t)) {
        if (t.code == 26) {
            Place p;
            ReadPlace(t.body, t.len, p);
            Buf act;
            bool newAct = false;
            if (!sp.list && p.depth == bgDepth && (p.flags & PF_MATRIX)) {
                p.m.scale = true;
                p.m.sy = (int32_t)(p.m.sy * stretch + 0.5);
                p.m.ty = cy + (int32_t)((p.m.ty - cy) * stretch);
            } else if (p.depth < 256 && named[p.depth] && (p.flags & PF_MATRIX)) {
                double s = p.m.scale ? p.m.sy / 65536.0 : 1.0;
                p.m.ty += (int32_t)(shift[p.depth] * s);
            }
            if (p.name && p.act && p.depth == depthCredits)
                newAct = RewriteClipActions(p.act, p.actLen, toCredits, toCreditsNew, 1, act);
            if (p.name && p.act && p.depth == depthBack)
                newAct = RewriteClipActions(p.act, p.actLen, toBack, toBackNew, 1, act);
            WritePlace(out, p, newAct ? &act : nullptr);
            if (p.depth == depthCredits) {
                Place c = p;
                c.depth = (uint16_t)newDepth;
                if (c.flags & PF_MATRIX) c.m.ty += (int32_t)(newOffset * (c.m.scale ? c.m.sy / 65536.0 : 1.0));
                Buf cact;
                bool ok = true;
                if (c.name) c.name = sp.button;
                if (c.act) ok = RewriteClipActions(p.act, p.actLen, sp.copyFrom, sp.copyTo, sp.copies, cact);
                if (!ok) return false;
                WritePlace(out, c, c.act ? &cact : nullptr);
                clones++;
            }
            continue;
        }
        if (t.code == 28 && t.len == 2 && (t.body[0] | t.body[1] << 8) == depthCredits) {
            out.put(t.raw, t.rawLen);
            Buf r;
            r.u16(newDepth);
            Tag(out, 28, r);
            continue;
        }
        if (t.code == 12 && !script && t.len > 2 && Contains(t.body, t.len, sp.handler) && Contains(t.body, t.len, "addEventListener")) {
            size_t end = t.len - 1;                                 // before ActionEnd
            if (t.body[end] != 0) return false;
            if (end && t.body[end - 1] == 0x07) end--;              // and before stop()
            Buf s;
            s.put(t.body, end);
            sp.script(sp, s);
            s.put(t.body + end, t.len - end);
            Tag(out, 12, s);
            script = true;
            continue;
        }
        out.put(t.raw, t.rawLen);
        if (t.code == 0) break;
    }
    return script && clones >= (sp.list ? 1 : 2);
}

}  // namespace

// in: a whole uncompressed movie ("UEF" or "FWS"). which: 1 the settings row, 2 the sandbox row, 4 the
// More from TRG Studios row, 8 the Achievements row. On success *out (malloc) and *outLen hold the
// patched movie and the result is the rows added (1 | 2 | 4 | 8).
int PatchMenuMovie(const uint8_t* in, size_t n, uint8_t** out, size_t* outLen, int which) {
    *out = nullptr;
    *outLen = 0;
    if (n < 21 || !((in[0] == 'U' && in[1] == 'E' && in[2] == 'F') || (in[0] == 'F' && in[1] == 'W' && in[2] == 'S'))) return 0;
    uint32_t declared; memcpy(&declared, in + 4, 4);
    if (declared > n) return 0;
    n = declared;
    if (!Contains(in, n, "m_howtoplay") || !Contains(in, n, "onCreditsButtonClick")) return 0;
    if (!Contains(in, n, "onChallengeButtonClick")) which &= ~2;
    BitR r{ in + 8, 0 };
    int nb = r.u(5);
    size_t at = 8 + (5 + 4 * nb + 7) / 8 + 4;
    Buf o;
    o.put(in, at);
    int patched = 0;
    TagRef t;
    while (NextTag(in, n, at, t)) {
        Buf sprite, play, more, ach;
        if (t.code == 39 && (which & 1) && !(patched & 1) && Contains(t.body, t.len, "m_credits") && Contains(t.body, t.len, "m_back") &&
            PatchSprite(kOptions, t.body, t.len, sprite)) {
            Tag(o, 39, sprite);
            patched |= 1;
        } else if (t.code == 39 && (which & 2) && !(patched & 2) && Contains(t.body, t.len, "m_challenge") &&
                   Contains(t.body, t.len, "m_continue") && PatchSprite(kPlay, t.body, t.len, play)) {
            Tag(o, 39, play);
            patched |= 2;
        } else if (t.code == 39 && (which & 12) && !(patched & 12) && Contains(t.body, t.len, "m_dustpedia") && Contains(t.body, t.len, "m_profiles") &&
                   Contains(t.body, t.len, "onDustpediaButtonClick")) {
            // More from TRG Studios first, then Achievements between it and Memory of the Tribe.
            int want = which & 12;
            s_listRows = want;
            s_listLast = !(want & 8);
            bool m = (want & 4) && PatchSprite(kMore, t.body, t.len, more);
            if (!m) s_listRows &= ~4;
            s_listLast = true;
            bool a = (want & 8) && (m ? PatchSprite(kAchRow, more.p, more.n, ach) : PatchSprite(kAchRow, t.body, t.len, ach));
            if (!a && m && (want & 8)) {                // the wrappers are still to come: make the first again
                s_listRows = 4;
                more.n = 0;
                m = PatchSprite(kMore, t.body, t.len, more);
            }
            if (a) Tag(o, 39, ach);
            else if (m) Tag(o, 39, more);
            else o.put(t.raw, t.rawLen);
            patched |= (m ? 4 : 0) | (a ? 8 : 0);
        } else o.put(t.raw, t.rawLen);
        if (t.code == 0) break;
    }
    if (!patched || at != n) return 0;
    uint32_t total = (uint32_t)o.n;
    memcpy(o.p + 4, &total, 4);
    *out = o.p;
    *outLen = o.n;
    o.p = nullptr;
    return patched;
}

// The Control settings movie (keyConfigMenu.feu) has two sets of pad labels: Pad_XBox_Text for the
// Xbox 360 picture and Pad_Common_Text for the PlayStation 3 and generic ones. The latter sets its
// L2 and R2 labels ("Absorb matter", "Release matter") in its first frame, before the labels exist,
// so they keep their placeholder text "L2" and "R2"; Pad_XBox_Text does it a frame later. The fix
// moves those first-frame scripts after the first frame. Same size; returns 1 when done.
int FixPadLabels(const uint8_t* in, size_t n, uint8_t** out, size_t* outLen) {
    *out = nullptr;
    *outLen = 0;
    if (n < 21 || !((in[0] == 'U' && in[1] == 'E' && in[2] == 'F') || (in[0] == 'F' && in[1] == 'W' && in[2] == 'S'))) return 0;
    uint32_t declared; memcpy(&declared, in + 4, 4);
    if (declared > n) return 0;
    n = declared;
    if (!Contains(in, n, "Pad_Common_Text") || !Contains(in, n, "m_cont_L2")) return 0;
    BitR r{ in + 8, 0 };
    int nb = r.u(5);
    size_t at = 8 + (5 + 4 * nb + 7) / 8 + 4;
    uint8_t* o = nullptr;
    int fixed = 0;
    TagRef t;
    while (NextTag(in, n, at, t)) {
        if (t.code == 0) break;
        if (t.code != 39 || t.len < 4 || !Contains(t.body, t.len, "m_cont_L2")) continue;
        size_t sub = 4, first = 0;            // first: where the first ShowFrame ends
        TagRef s, show{};
        Buf acts, rest;
        bool mention = false;
        while (NextTag(t.body, t.len, sub, s)) {
            if (s.code == 1) { show = s; first = sub; break; }
            if (s.code == 12) {
                acts.put(s.raw, s.rawLen);
                mention |= Contains(s.body, s.len, "m_cont_L2") || Contains(s.body, s.len, "m_cont_R2");
            } else rest.put(s.raw, s.rawLen);
            if (s.code == 0) break;
        }
        if (!first || !mention || first >= t.len) continue;   // a one-frame sprite keeps its scripts
        if (!o) {
            o = (uint8_t*)malloc(n);
            if (!o) return 0;
            memcpy(o, in, n);
        }
        uint8_t* dst = o + (t.body - in) + 4;
        memcpy(dst, rest.p, rest.n);
        memcpy(dst + rest.n, show.raw, show.rawLen);
        memcpy(dst + rest.n + show.rawLen, acts.p, acts.n);
        fixed = 1;
    }
    if (!fixed) { free(o); return 0; }
    *out = o;
    *outLen = n;
    return 1;
}

// Text boxes (newProfileDialog.feu: "Enter profile name", a fire TextInput named textEditBox) give the
// patch no sign that they are shown: the on-screen keyboard (settings.cpp) needs one. The dialog is a
// sub-menu: the menu manager calls its onActivate when it is shown and onDeactivate when it is hidden.
// The patch adds, after the root script, a DoAction that sends PCUIEvents id 7701 ("a text box is
// shown") now and from onActivate, and 7702 ("hidden") from onDeactivate, wrapped around the movie's
// own. The game ignores ids above 999 it does not know; menu.cpp takes these before it sees them.
extern const char* const kTextShown;
const char* const kTextShown = "7701";
extern const char* const kTextHidden;
const char* const kTextHidden = "7702";

static void SendId(Asm& a, const char* id) {          // fscommand2("Send", id, ""): one value, as the game's own
    a.push("");
    a.pushInt(atoi(id));
    a.push("Send");
    a.pushInt(3);
    a.op(0x2d);
    a.op(0x17);
}

int PatchTextDialog(const uint8_t* in, size_t n, uint8_t** out, size_t* outLen) {
    *out = nullptr;
    *outLen = 0;
    if (n < 21 || !((in[0] == 'U' && in[1] == 'E' && in[2] == 'F') || (in[0] == 'F' && in[1] == 'W' && in[2] == 'S'))) return 0;
    uint32_t declared; memcpy(&declared, in + 4, 4);
    if (declared > n) return 0;
    n = declared;
    if (!Contains(in, n, "textEditBox") || !Contains(in, n, "TEXT_ACCEPT") || Contains(in, n, "fdcpDeactivate")) return 0;
    BitR r{ in + 8, 0 };
    int nb = r.u(5);
    size_t at = 8 + (5 + 4 * nb + 7) / 8 + 4;
    Buf o;
    o.put(in, at);
    bool added = false;
    TagRef t;
    while (NextTag(in, n, at, t)) {
        o.put(t.raw, t.rawLen);
        if (t.code == 12 && !added && Contains(t.body, t.len, "textEditBox")) {
            Asm s, shown, hidden;
            SendId(s, kTextShown);
            SendId(shown, kTextShown);
            DefFunction(s, "onActivate", shown);
            s.push("fdcpDeactivate");                 // fdcpDeactivate = onDeactivate
            s.getVar("onDeactivate");
            s.op(0x1d);
            SendId(hidden, kTextHidden);              // function onDeactivate() { ...; return fdcpDeactivate(); }
            hidden.pushInt(0);
            hidden.push("fdcpDeactivate");
            hidden.op(0x3d);
            hidden.op(0x3e);
            DefFunction(s, "onDeactivate", hidden);
            s.op(0);
            Buf body;
            body.buf(s.b);
            Tag(o, 12, body);
            added = true;
        }
        if (t.code == 0) break;
    }
    if (!added || at != n) return 0;
    uint32_t total = (uint32_t)o.n;
    memcpy(o.p + 4, &total, 4);
    *out = o.p;
    *outLen = o.n;
    o.p = nullptr;
    return 1;
}
