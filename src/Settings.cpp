// Settings.cpp
#include "Common.h"
#include "Util.h"
#include "Hotkey.h"
#include "Config.h"
#include "Launcher.h"
#include "Settings.h"
#include <unordered_map>

static HWND g_hSettings = nullptr;

// ----------------------------------------------------------------------------
//  설정 창
// ----------------------------------------------------------------------------
struct HRow { Node* node; Node* parent; int depth; };
static std::vector<HRow> g_hrows;
static std::vector<HWND> g_pages[4];
static std::vector<HWND> g_catGeneral, g_catAppearance;
static HWND g_hTab, g_lvHot, g_lvKw;
static HWND g_chkStart, g_chkShowFav, g_edHotkey, g_edMenuHotkey, g_edFavHotkey;
static HWND g_lbCat, g_btnBorderClr, g_btnBgClr, g_btnLangKo, g_btnLangEn;
static bool g_keepWork = false;
static const wchar_t* WTr(const wchar_t* ko, const wchar_t* en) { return g_work.lang == L"en" ? en : ko; }
static HIMAGELIST g_imlHot = nullptr;
static HIMAGELIST g_imlFavState = nullptr;
static HWND g_edInline = nullptr, g_inlineLv = nullptr;
static int g_inlineRow = -1, g_inlineCol = -1;
static bool g_inlineBusy = false;
static bool g_refreshing = false;
static int g_dragRow = -1, g_dropRow = -1;
static HWND g_dragLv = nullptr;
static std::unordered_map<std::wstring, std::wstring> g_origHotkeys;

static void CaptureOrigRec(const Node& n) {
    for (const auto& c : n.children) {
        g_origHotkeys[c.id] = c.hotkey;
        CaptureOrigRec(c);
    }
}
static void CaptureOrigHotkeys(const Node& root) {
    g_origHotkeys.clear();
    CaptureOrigRec(root);
}
static bool IsHotkeyChanged(const Node* n) {
    if (!n) return false;
    auto it = g_origHotkeys.find(n->id);
    if (it == g_origHotkeys.end()) return false;  // 새로 추가한 항목은 강조하지 않음
    return it->second != n->hotkey;               // 저장돼 있던 핫키와 달라졌을 때만 강조
}

// 즐겨찾기 상태 이미지 리스트 생성 (state 1: 미등록 투명, state 2: 금색 별 ★)
static HIMAGELIST CreateFavStateImageList() {
    int sz = S(16);
    HIMAGELIST iml = ImageList_Create(sz, sz, ILC_COLOR32 | ILC_MASK, 2, 0);
    if (!iml) return nullptr;

    HDC sdc = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(sdc);
    HBITMAP bmpBlank = CreateCompatibleBitmap(sdc, sz, sz);
    HBITMAP bmpStar = CreateCompatibleBitmap(sdc, sz, sz);
    HBITMAP maskBlank = CreateBitmap(sz, sz, 1, 1, nullptr);
    HBITMAP maskStar = CreateBitmap(sz, sz, 1, 1, nullptr);

    // 1번 이미지: 완전 투명 (비즐겨찾기)
    HGDIOBJ ob = SelectObject(dc, bmpBlank);
    RECT rc = {0, 0, sz, sz};
    FillRect(dc, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
    SelectObject(dc, maskBlank);
    PatBlt(dc, 0, 0, sz, sz, WHITENESS);

    // 2번 이미지: 노란색/금색 채워진 별 (즐겨찾기)
    SelectObject(dc, bmpStar);
    FillRect(dc, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
    HFONT f = CreateFontW(-S(13), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI Symbol");
    HGDIOBJ of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 195, 0));
    DrawTextW(dc, L"★", -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    SelectObject(dc, maskStar);
    PatBlt(dc, 0, 0, sz, sz, WHITENESS);
    SetTextColor(dc, RGB(0, 0, 0));
    DrawTextW(dc, L"★", -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    SelectObject(dc, of);
    DeleteObject(f);
    SelectObject(dc, ob);

    ImageList_Add(iml, bmpBlank, maskBlank);
    ImageList_Add(iml, bmpStar, maskStar);

    DeleteObject(bmpBlank);
    DeleteObject(bmpStar);
    DeleteObject(maskBlank);
    DeleteObject(maskStar);
    DeleteDC(dc);
    ReleaseDC(nullptr, sdc);
    return iml;
}

static HWND Mk(int page, const wchar_t* cls, const wchar_t* txt, DWORD st, int x, int y, int w, int h, int id, DWORD ex = 0) {
    HWND c = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_CLIPSIBLINGS | st, S(x), S(y), S(w), S(h),
                             g_hSettings, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    if (page >= 0) g_pages[page].push_back(c);
    return c;
}
static HWND MkCat(std::vector<HWND>& cat, const wchar_t* cls, const wchar_t* txt, DWORD st, int x, int y, int w, int h, int id, DWORD ex = 0) {
    HWND c = Mk(2, cls, txt, st, x, y, w, h, id, ex);
    cat.push_back(c);
    return c;
}
static void AddCol(HWND lv, int idx, const wchar_t* t, int w) {
    LVCOLUMNW c = {};
    c.mask = LVCF_TEXT | LVCF_WIDTH;
    c.pszText = const_cast<wchar_t*>(t);
    c.cx = S(w);
    ListView_InsertColumn(lv, idx, &c);
}
static bool CloseInlineEdit(bool commit);
static void StartInlineEdit(HWND lv, int row, int col);
static void DropFilesOnList(HWND lv, HDROP hDrop);

static void SwitchCat(int cat) {
    for (HWND c : g_catGeneral) ShowWindow(c, cat == 0 ? SW_SHOW : SW_HIDE);
    for (HWND c : g_catAppearance) ShowWindow(c, cat == 1 ? SW_SHOW : SW_HIDE);
}

static void SwitchTab(int t) {
    CloseInlineEdit(true);
    for (int p = 0; p < 4; p++)
        for (HWND c : g_pages[p]) ShowWindow(c, p == t ? SW_SHOW : SW_HIDE);
    if (t == 2 && g_lbCat) {
        int cat = (int)SendMessageW(g_lbCat, LB_GETCURSEL, 0, 0);
        SwitchCat(cat < 0 ? 0 : cat);
    }
}

// --- 숫자 핫키 탭 -------------------------------------------------------------
static void Flatten(Node& parent, int depth) {
    for (auto& c : parent.children) {
        g_hrows.push_back({&c, &parent, depth});
        if (c.folder && c.expanded) Flatten(c, depth + 1);
    }
}
static int HotSel() { return ListView_GetNextItem(g_lvHot, -1, LVNI_SELECTED); }

static void RestoreListScroll(HWND lv, int topIdx, int count) {
    if (topIdx <= 0 || count <= 0) return;
    RECT r0 = {};
    if (ListView_GetItemRect(lv, 0, &r0, LVIR_BOUNDS) && r0.bottom > r0.top)
        ListView_Scroll(lv, 0, std::min(topIdx, count - 1) * (r0.bottom - r0.top));
}

static void RefreshHot(const std::wstring& selId) {
    g_refreshing = true;
    int topIdx = ListView_GetTopIndex(g_lvHot);
    SendMessageW(g_lvHot, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g_lvHot);
    g_hrows.clear();
    Flatten(g_work.root, 0);
    int sel = -1;
    for (int i = 0; i < (int)g_hrows.size(); i++) {
        Node* n = g_hrows[i].node;
        std::wstring t = (n->folder ? (n->expanded ? L"[-] " : L"[+] ") : L"") + n->name;
        LVITEMW it = {};
        it.mask = LVIF_TEXT | LVIF_IMAGE | LVIF_INDENT | LVIF_STATE;
        it.iItem = i;
        it.iImage = I_IMAGECALLBACK;
        it.iIndent = g_hrows[i].depth;
        it.state = INDEXTOSTATEIMAGEMASK(n->favorite ? 2 : 1);
        it.stateMask = LVIS_STATEIMAGEMASK;
        it.pszText = const_cast<wchar_t*>(t.c_str());
        ListView_InsertItem(g_lvHot, &it);
        ListView_SetItemText(g_lvHot, i, 1, const_cast<wchar_t*>(n->hotkey.c_str()));
        ListView_SetItemText(g_lvHot, i, 2, const_cast<wchar_t*>(n->command.c_str()));
        if (!selId.empty() && n->id == selId) sel = i;
    }
    RestoreListScroll(g_lvHot, topIdx, (int)g_hrows.size());
    if (sel >= 0) {
        ListView_SetItemState(g_lvHot, sel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(g_lvHot, sel, FALSE);
    }
    SendMessageW(g_lvHot, WM_SETREDRAW, TRUE, 0);
    g_refreshing = false;
}

static void ToggleHotFav() {
    int i = HotSel();
    if (i < 0 || i >= (int)g_hrows.size()) return;
    Node* n = g_hrows[i].node;
    n->favorite = !n->favorite;
    ListView_SetItemState(g_lvHot, i, INDEXTOSTATEIMAGEMASK(n->favorite ? 2 : 1), LVIS_STATEIMAGEMASK);
}

static bool HotkeyUsed(Node* parent, const std::wstring& hk, const Node* except) {
    for (auto& c : parent->children) {
        if (&c == except) continue;
        if (c.hotkey.size() == 1 && hk.size() == 1) {
            if (towlower(c.hotkey[0]) == towlower(hk[0])) return true;
        } else if (c.hotkey == hk) return true;
    }
    return false;
}

static std::wstring AutoHotkey(Node* parent) {
    for (wchar_t c = L'1'; c <= L'9'; c++) {
        std::wstring t(1, c);
        if (!HotkeyUsed(parent, t, nullptr)) return t;
    }
    if (!HotkeyUsed(parent, L"0", nullptr)) return L"0";
    for (wchar_t c = L'a'; c <= L'z'; c++) {
        std::wstring t(1, c);
        if (!HotkeyUsed(parent, t, nullptr)) return t;
    }
    return L"";
}

static wchar_t NextHotkeyChar(wchar_t c) {
    if (c >= L'0' && c <= L'8') return (wchar_t)(c + 1);
    if (c == L'9') return L'a';
    if (c >= L'a' && c <= L'y') return (wchar_t)(c + 1);
    if (c >= L'A' && c <= L'Y') return (wchar_t)towlower(c + 1);
    return 0;
}

static void ShiftHotkeyConflict(Node* parent, const std::wstring& hk, Node* owner) {
    if (hk.empty()) return;
    for (auto& c : parent->children) {
        if (&c == owner) continue;
        bool match = (c.hotkey.size() == 1 && hk.size() == 1)
                         ? (towlower(c.hotkey[0]) == towlower(hk[0]))
                         : (c.hotkey == hk);
        if (match) {
            wchar_t next = (c.hotkey.size() == 1) ? NextHotkeyChar(c.hotkey[0]) : 0;
            if (next == 0) {
                c.hotkey.clear();
            } else {
                std::wstring nextStr(1, next);
                c.hotkey = nextStr;
                ShiftHotkeyConflict(parent, nextStr, &c);
            }
            break;
        }
    }
}

static int IndexInParent(const Node* parent, const Node* n) {
    for (int i = 0; i < (int)parent->children.size(); i++)
        if (&parent->children[i] == n) return i;
    return -1;
}

// 바로 위 항목의 핫키 다음 키부터 순서대로 훑어 같은 뎁스에서 겹치지 않는 첫 키를 반환 (없으면 빈 문자열)
static std::wstring NextFreeHotkeyAfter(Node* parent, const std::wstring& above) {
    if (above.size() != 1) return L"";
    wchar_t c = above[0];
    for (int guard = 0; guard < 64; guard++) {
        c = NextHotkeyChar(c);
        if (!c) return L"";
        std::wstring t(1, c);
        if (!HotkeyUsed(parent, t, nullptr)) return t;
    }
    return L"";
}

// 선택/드롭된 행 기준 삽입 위치: 폴더 → 그 하위 맨 끝, 항목 → 같은 레벨 바로 아래, 행 없음 → 최상위 맨 끝
static void HotTargetFromRow(int row, Node*& parent, int& pos) {
    parent = &g_work.root;
    pos = (int)g_work.root.children.size();
    if (row >= 0 && row < (int)g_hrows.size()) {
        Node* sel = g_hrows[row].node;
        if (sel->folder) {
            parent = sel;
            sel->expanded = true;
            pos = (int)sel->children.size();
        } else {
            parent = g_hrows[row].parent;
            pos = IndexInParent(parent, sel) + 1;
        }
    }
}

// 노드 삽입: 핫키는 위 항목의 다음 키(겹치면 건너뜀)로 배정. 사용 가능한 핫키가 없으면 false
static bool InsertHotNode(Node* parent, int pos, bool folder, const std::wstring& name, const std::wstring& cmd, std::wstring& newId) {
    std::wstring hk;
    if (pos > 0) hk = NextFreeHotkeyAfter(parent, parent->children[pos - 1].hotkey);
    if (hk.empty()) hk = AutoHotkey(parent);
    if (hk.empty()) {
        MessageBoxW(g_hSettings, L"이 뎁스에는 더 이상 추가할 수 없습니다. (사용 가능한 핫키 없음)", L"mkRun", MB_OK | MB_ICONINFORMATION);
        return false;
    }
    Node n;
    n.id = NewId();
    n.folder = folder;
    n.hotkey = hk;
    n.name = name;
    n.command = folder ? std::wstring() : cmd;
    parent->children.insert(parent->children.begin() + pos, n);
    newId = n.id;
    return true;
}

// 항목/폴더 추가: 이름 "New", 명령은 비움 → 바로 이름 편집
static void AddHot(bool folder) {
    CloseInlineEdit(true);
    Node* parent;
    int pos;
    std::wstring id;
    HotTargetFromRow(HotSel(), parent, pos);
    if (!InsertHotNode(parent, pos, folder, L"New", L"", id)) return;
    RefreshHot(id);
    StartInlineEdit(g_lvHot, HotSel(), 0);
}

static void DelHot() {
    int i = HotSel();
    if (i < 0 || i >= (int)g_hrows.size()) return;
    HRow r = g_hrows[i];
    if (r.node->folder && !r.node->children.empty() &&
        MessageBoxW(g_hSettings, L"하위 항목도 모두 삭제됩니다. 계속할까요?", L"mkRun", MB_YESNO | MB_ICONQUESTION) != IDYES)
        return;
    for (auto it = r.parent->children.begin(); it != r.parent->children.end(); ++it)
        if (&*it == r.node) { r.parent->children.erase(it); break; }
    RefreshHot(L"");
}

static void ToggleHot(int i, int forceState /*-1 토글, 0 접기, 1 펼치기*/) {
    if (i < 0 || i >= (int)g_hrows.size()) return;
    Node* n = g_hrows[i].node;
    if (!n->folder) return;
    n->expanded = forceState < 0 ? !n->expanded : (forceState == 1);
    std::wstring id = n->id;
    RefreshHot(id);
}

// --- 키워드 탭 ----------------------------------------------------------------
static int KwSel() { return ListView_GetNextItem(g_lvKw, -1, LVNI_SELECTED); }
static void RefreshKw(int sel) {
    g_refreshing = true;
    int topIdx = ListView_GetTopIndex(g_lvKw);
    SendMessageW(g_lvKw, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g_lvKw);
    for (int i = 0; i < (int)g_work.keywords.size(); i++) {
        LVITEMW it = {};
        it.mask = LVIF_TEXT | LVIF_STATE;
        it.iItem = i;
        it.state = INDEXTOSTATEIMAGEMASK(g_work.keywords[i].favorite ? 2 : 1);
        it.stateMask = LVIS_STATEIMAGEMASK;
        it.pszText = const_cast<wchar_t*>(g_work.keywords[i].keyword.c_str());
        ListView_InsertItem(g_lvKw, &it);
        ListView_SetItemText(g_lvKw, i, 1, const_cast<wchar_t*>(g_work.keywords[i].command.c_str()));
    }
    RestoreListScroll(g_lvKw, topIdx, (int)g_work.keywords.size());
    if (sel >= 0 && sel < (int)g_work.keywords.size()) {
        ListView_SetItemState(g_lvKw, sel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(g_lvKw, sel, FALSE);
    }
    SendMessageW(g_lvKw, WM_SETREDRAW, TRUE, 0);
    g_refreshing = false;
}
static void ToggleKwFav() {
    int i = KwSel();
    if (i < 0 || i >= (int)g_work.keywords.size()) return;
    g_work.keywords[i].favorite = !g_work.keywords[i].favorite;
    ListView_SetItemState(g_lvKw, i, INDEXTOSTATEIMAGEMASK(g_work.keywords[i].favorite ? 2 : 1), LVIS_STATEIMAGEMASK);
}
// 이미 있는 키워드(대소문자 무시)와 겹치면 뒤에 숫자(2, 3, ...)를 붙여 구분 (except: 검사에서 제외할 자기 자신의 행)
static std::wstring UniqueKeyword(const std::wstring& base, int except = -1) {
    auto used = [except](const std::wstring& k) {
        std::wstring lk = ToLower(k);
        for (int i = 0; i < (int)g_work.keywords.size(); i++)
            if (i != except && ToLower(g_work.keywords[i].keyword) == lk) return true;
        return false;
    };
    if (!used(base)) return base;
    for (int i = 2; i < 10000; i++) {
        std::wstring c = base + std::to_wstring(i);
        if (!used(c)) return c;
    }
    return base;
}

// 키워드 추가: 키워드 "New", 명령 비움 → 선택 항목 바로 아래에 넣고 바로 키워드 칸 편집
static void AddKw() {
    CloseInlineEdit(true);
    int i = KwSel();
    int n = (int)g_work.keywords.size();
    int pos = (i >= 0 && i < n) ? i + 1 : n;
    Keyword k;
    k.keyword = UniqueKeyword(L"New");
    g_work.keywords.insert(g_work.keywords.begin() + pos, k);
    RefreshKw(pos);
    StartInlineEdit(g_lvKw, pos, 0);
}
static void DelKw() {
    int i = KwSel();
    if (i < 0 || i >= (int)g_work.keywords.size()) return;
    g_work.keywords.erase(g_work.keywords.begin() + i);
    RefreshKw(std::min(i, (int)g_work.keywords.size() - 1));
}

// --- 리스트뷰 인라인 직접 수정 --------------------------------------------------
static bool CloseInlineEdit(bool commit) {
    if (!g_edInline || g_inlineBusy) return true;
    g_inlineBusy = true;
    bool ok = true;
    HWND ed = g_edInline, lv = g_inlineLv;
    int row = g_inlineRow, col = g_inlineCol;
    std::wstring val = Trim(GetText(ed));
    g_edInline = nullptr; g_inlineLv = nullptr; g_inlineRow = -1; g_inlineCol = -1;
    DestroyWindow(ed);

    if (commit) {
        if (lv == g_lvHot && row >= 0 && row < (int)g_hrows.size()) {
            HRow r = g_hrows[row];
            if (col == 0) {
                if (val.empty()) { MessageBoxW(g_hSettings, L"이름을 입력하세요.", L"mkRun", MB_OK | MB_ICONWARNING); ok = false; }
                else { r.node->name = val; RefreshHot(r.node->id); }
            } else if (col == 1) {
                if (val.size() != 1 || iswspace(val[0])) {
                    MessageBoxW(g_hSettings, L"핫키는 공백이 아닌 한 글자여야 합니다.", L"mkRun", MB_OK | MB_ICONWARNING);
                    ok = false;
                } else { r.node->hotkey = val; ShiftHotkeyConflict(r.parent, val, r.node); RefreshHot(r.node->id); }
            } else if (col == 2 && !r.node->folder) {
                if (val.empty()) {
                    if (!r.node->command.empty()) { MessageBoxW(g_hSettings, L"명령을 입력하세요.", L"mkRun", MB_OK | MB_ICONWARNING); ok = false; }
                } else { r.node->command = val; RefreshHot(r.node->id); }
            }
        } else if (lv == g_lvKw && row >= 0 && row < (int)g_work.keywords.size()) {
            if (col == 0) {
                if (val.empty()) { MessageBoxW(g_hSettings, L"키워드를 입력하세요.", L"mkRun", MB_OK | MB_ICONWARNING); ok = false; }
                else if (val[0] >= L'0' && val[0] <= L'9') {
                    MessageBoxW(g_hSettings, L"키워드의 첫 글자는 숫자로 시작할 수 없습니다.\n(숫자 0으로 시작하면 핫키 모드로 동작합니다.)", L"mkRun", MB_OK | MB_ICONWARNING);
                    ok = false;
                } else { g_work.keywords[row].keyword = UniqueKeyword(val, row); RefreshKw(row); }
            } else if (col == 1) {
                if (val.empty()) {
                    if (!g_work.keywords[row].command.empty()) { MessageBoxW(g_hSettings, L"명령을 입력하세요.", L"mkRun", MB_OK | MB_ICONWARNING); ok = false; }
                } else { g_work.keywords[row].command = val; RefreshKw(row); }
            }
        }
    }
    g_inlineBusy = false;
    return ok;
}

static LRESULT CALLBACK InlineEditProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    switch (m) {
    case WM_GETDLGCODE: return DLGC_WANTALLKEYS;
    case WM_KEYDOWN:
        if (w == VK_TAB) {  // Tab / Shift+Tab: 같은 행의 다음/이전 칸으로 이어서 편집
            HWND lv = g_inlineLv;
            int row = g_inlineRow, col = g_inlineCol;
            int last = (lv == g_lvHot) ? 2 : 1;
            if (lv == g_lvHot && row >= 0 && row < (int)g_hrows.size() && g_hrows[row].node->folder) last = 1;  // 폴더는 명령 칸 없음
            int next = col + ((GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1);
            bool ok = CloseInlineEdit(true);
            if (ok && lv && next >= 0 && next <= last) StartInlineEdit(lv, row, next);
            else if (lv) SetFocus(lv);
            return 0;
        }
        if (w == VK_RETURN) {
            HWND lv = g_inlineLv;
            CloseInlineEdit(true);
            if (lv) SetFocus(lv);
            return 0;
        }
        if (w == VK_ESCAPE) {
            HWND lv = g_inlineLv;
            CloseInlineEdit(false);
            if (lv) SetFocus(lv);
            return 0;
        }
        break;
    case WM_CHAR:
        if (w == VK_TAB) return 0;
        if (g_inlineLv == g_lvHot && g_inlineCol == 1 && w >= 32 && w != 127) {
            wchar_t ch = (wchar_t)w;
            if (ch == L' ') { MessageBeep(MB_OK); return 0; }
            wchar_t buf[2] = {ch, 0};
            SetWindowTextW(h, buf);
            SendMessageW(h, EM_SETSEL, 1, 1);
            return 0;
        }
        break;
    case WM_KILLFOCUS:
        CloseInlineEdit(true);
        return 0;
    }
    return DefSubclassProc(h, m, w, l);
}

static bool IsDescendant(const Node* anc, const Node* target) {
    if (anc == target) return true;
    for (const auto& c : anc->children)
        if (IsDescendant(&c, target)) return true;
    return false;
}

static Node* FindParentNode(Node& root, Node* target) {
    for (auto& c : root.children) {
        if (&c == target) return &root;
        if (c.folder) {
            if (Node* p = FindParentNode(c, target)) return p;
        }
    }
    return nullptr;
}

static void MoveHotStep(int dir /* -1: 위로, +1: 아래로 */) {
    int i = HotSel();
    if (i < 0 || i >= (int)g_hrows.size()) return;
    HRow cur = g_hrows[i];
    int curPos = IndexInParent(cur.parent, cur.node);
    if (curPos < 0) return;
    std::wstring movedId = cur.node->id;

    int newPos = curPos + dir;
    if (newPos >= 0 && newPos < (int)cur.parent->children.size()) {
        std::swap(cur.parent->children[curPos], cur.parent->children[newPos]);
        RefreshHot(movedId);
        return;
    }

    // 같은 뎁스 경계: 상위(부모)와 동등한 계층으로 이동
    if (cur.parent == &g_work.root) return;
    Node* grandParent = FindParentNode(g_work.root, cur.parent);
    if (!grandParent) return;
    int parentPos = IndexInParent(grandParent, cur.parent);
    if (parentPos < 0) return;

    std::wstring hk = cur.node->hotkey;
    if (HotkeyUsed(grandParent, hk, nullptr)) {
        hk = AutoHotkey(grandParent);
        if (hk.empty()) {
            MessageBoxW(g_hSettings, L"대상 폴더(뎁스)에 빈 핫키가 없어 이동할 수 없습니다.", L"mkRun", MB_OK | MB_ICONWARNING);
            return;
        }
    }

    Node moved = *cur.node;
    moved.hotkey = hk;
    cur.parent->children.erase(cur.parent->children.begin() + curPos);
    int insertPos = (dir < 0) ? parentPos : parentPos + 1;
    grandParent->children.insert(grandParent->children.begin() + insertPos, moved);
    RefreshHot(movedId);
}

static void MoveHotRow(int srcIdx, int dstIdx) {
    if (srcIdx < 0 || srcIdx >= (int)g_hrows.size() || srcIdx == dstIdx) return;
    HRow src = g_hrows[srcIdx];
    Node* newParent = &g_work.root;
    int insertPos = (int)g_work.root.children.size();

    if (dstIdx >= 0 && dstIdx < (int)g_hrows.size()) {
        HRow dst = g_hrows[dstIdx];
        if (src.node->folder && IsDescendant(src.node, dst.node)) return;
        if (dst.node->folder) {
            if (src.parent == dst.node) return;
            newParent = dst.node;
            dst.node->expanded = true;
            insertPos = (int)newParent->children.size();
        } else {
            newParent = dst.parent;
            insertPos = 0;
            for (int i = 0; i < (int)newParent->children.size(); i++) {
                if (&newParent->children[i] == dst.node) { insertPos = i; break; }
            }
        }
    }

    std::wstring hk = src.node->hotkey;
    if (src.parent != newParent && HotkeyUsed(newParent, hk, nullptr)) {
        hk = AutoHotkey(newParent);
        if (hk.empty()) {
            MessageBoxW(g_hSettings, L"대상 폴더(뎁스)에 빈 핫키가 없어 이동할 수 없습니다.", L"mkRun", MB_OK | MB_ICONWARNING);
            return;
        }
    }

    Node moved = *src.node;
    moved.hotkey = hk;
    std::wstring movedId = moved.id;

    int srcPos = -1;
    for (int i = 0; i < (int)src.parent->children.size(); i++) {
        if (&src.parent->children[i] == src.node) { srcPos = i; break; }
    }
    if (srcPos < 0) return;
    src.parent->children.erase(src.parent->children.begin() + srcPos);
    if (src.parent == newParent && srcPos < insertPos) insertPos--;
    insertPos = std::max(0, std::min(insertPos, (int)newParent->children.size()));
    newParent->children.insert(newParent->children.begin() + insertPos, moved);
    RefreshHot(movedId);
}

static void MoveKwRow(int srcIdx, int dstIdx) {
    int n = (int)g_work.keywords.size();
    if (srcIdx < 0 || srcIdx >= n || dstIdx < 0 || dstIdx >= n || srcIdx == dstIdx) return;
    Keyword moved = std::move(g_work.keywords[srcIdx]);
    g_work.keywords.erase(g_work.keywords.begin() + srcIdx);
    g_work.keywords.insert(g_work.keywords.begin() + dstIdx, std::move(moved));
    RefreshKw(dstIdx);
}

static void EndDrag(bool commit) {
    if (g_dragRow < 0 || !g_dragLv) return;
    HWND lv = g_dragLv;
    int src = g_dragRow, dst = g_dropRow;
    if (g_dropRow >= 0) ListView_SetItemState(lv, g_dropRow, 0, LVIS_DROPHILITED);
    g_dragRow = -1; g_dropRow = -1; g_dragLv = nullptr;
    if (GetCapture() == lv) ReleaseCapture();
    if (commit) {
        if (lv == g_lvHot) MoveHotRow(src, dst);
        else if (lv == g_lvKw) MoveKwRow(src, dst);
    }
}

static LRESULT CALLBACK LvScrollProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_DROPFILES) { DropFilesOnList(h, (HDROP)w); return 0; }
    if ((m == WM_VSCROLL || m == WM_HSCROLL || m == WM_MOUSEWHEEL) && g_edInline && g_inlineLv == h)
        CloseInlineEdit(true);
    if (g_dragLv == h && g_dragRow >= 0) {
        if (m == WM_MOUSEMOVE) {
            LVHITTESTINFO ht = {};
            ht.pt = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            int hit = ListView_HitTest(h, &ht);
            if (hit != g_dropRow) {
                if (g_dropRow >= 0) ListView_SetItemState(h, g_dropRow, 0, LVIS_DROPHILITED);
                g_dropRow = hit;
                if (g_dropRow >= 0) ListView_SetItemState(h, g_dropRow, LVIS_DROPHILITED, LVIS_DROPHILITED);
            }
            return 0;
        }
        if (m == WM_LBUTTONUP) { EndDrag(true); return 0; }
        if (m == WM_RBUTTONDOWN || (m == WM_KEYDOWN && w == VK_ESCAPE)) { EndDrag(false); return 0; }
        if (m == WM_CAPTURECHANGED) { EndDrag(false); return 0; }
    }
    return DefSubclassProc(h, m, w, l);
}

static void StartInlineEdit(HWND lv, int row, int col) {
    CloseInlineEdit(true);
    if (row < 0 || col < 0) return;
    std::wstring txt;
    if (lv == g_lvHot) {
        if (row >= (int)g_hrows.size() || col > 2) return;
        Node* n = g_hrows[row].node;
        if (col == 2 && n->folder) return;
        txt = (col == 0) ? n->name : (col == 1 ? n->hotkey : n->command);
    } else if (lv == g_lvKw) {
        if (row >= (int)g_work.keywords.size() || col > 1) return;
        txt = (col == 0) ? g_work.keywords[row].keyword : g_work.keywords[row].command;
    } else return;

    ListView_EnsureVisible(lv, row, FALSE);
    RECT rc = {};
    if (col == 0) ListView_GetSubItemRect(lv, row, 0, LVIR_LABEL, &rc);
    else ListView_GetSubItemRect(lv, row, col, LVIR_BOUNDS, &rc);

    DWORD st = WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL | (lv == g_lvHot && col == 1 ? ES_CENTER : 0);
    int w = std::max(S(40), (int)(rc.right - rc.left));
    int h = rc.bottom - rc.top;
    g_inlineLv = lv; g_inlineRow = row; g_inlineCol = col;
    g_edInline = CreateWindowExW(0, L"EDIT", txt.c_str(), st, rc.left, rc.top, w, h, lv, nullptr, g_hInst, nullptr);
    SendMessageW(g_edInline, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
    if (lv == g_lvHot && col == 1) SendMessageW(g_edInline, EM_LIMITTEXT, 1, 0);
    SetWindowSubclass(g_edInline, InlineEditProc, 3, 0);
    SetFocus(g_edInline);
    SendMessageW(g_edInline, EM_SETSEL, 0, -1);
}

// --- 파일/폴더를 목록에 끌어다 놓아 항목 추가 ----------------------------------------
static std::wstring BaseNameNoExt(const std::wstring& path) {
    std::wstring p = path;
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    size_t sl = p.find_last_of(L"\\/");
    std::wstring name = (sl == std::wstring::npos) ? p : p.substr(sl + 1);
    if (name.empty()) return path;  // 드라이브 루트 등
    DWORD a = GetFileAttributesW(path.c_str());
    bool isDir = (a != INVALID_FILE_ATTRIBUTES) && (a & FILE_ATTRIBUTE_DIRECTORY);
    if (!isDir) {
        size_t dot = name.find_last_of(L'.');
        if (dot != std::wstring::npos && dot > 0) name.resize(dot);
    }
    return name;
}

static void DropFilesOnList(HWND lv, HDROP hDrop) {
    CloseInlineEdit(true);
    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    POINT pt = {};
    DragQueryPoint(hDrop, &pt);
    std::vector<std::wstring> paths;
    for (UINT i = 0; i < count; i++) {
        UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
        std::wstring p(len + 1, L'\0');
        DragQueryFileW(hDrop, i, &p[0], len + 1);
        p.resize(len);
        if (!p.empty()) paths.push_back(p);
    }
    DragFinish(hDrop);
    if (paths.empty()) return;

    LVHITTESTINFO ht = {};
    ht.pt = pt;
    int row = ListView_HitTest(lv, &ht);
    if (lv == g_lvHot) {
        Node* parent;
        int pos;
        HotTargetFromRow(row, parent, pos);
        std::wstring lastId;
        for (auto& p : paths) {
            std::wstring id;
            if (!InsertHotNode(parent, pos, false, BaseNameNoExt(p), p, id)) break;
            pos++;
            lastId = id;
        }
        if (!lastId.empty()) RefreshHot(lastId);
    } else if (lv == g_lvKw) {
        int n = (int)g_work.keywords.size();
        int pos = (row >= 0 && row < n) ? row + 1 : n;
        int last = -1;
        for (auto& p : paths) {
            Keyword k;
            k.keyword = BaseNameNoExt(p);
            if (k.keyword[0] >= L'0' && k.keyword[0] <= L'9') k.keyword = L"_" + k.keyword;  // 숫자 시작 금지
            k.keyword = UniqueKeyword(k.keyword);
            k.command = p;
            g_work.keywords.insert(g_work.keywords.begin() + pos, k);
            last = pos++;
        }
        RefreshKw(last);
    }
}

// --- 리스트 우클릭 메뉴: 추가 / 삭제 / 즐겨찾기 ----------------------------------
enum { CTX_ADD_ITEM = 3001, CTX_ADD_FOLDER, CTX_UP, CTX_DOWN, CTX_DELETE, CTX_FAV };

static void ShowListContextMenu(HWND lv, LPARAM lp) {
    const bool hot = (lv == g_lvHot);
    POINT pt;
    int sel;
    if (GET_X_LPARAM(lp) == -1 && GET_Y_LPARAM(lp) == -1) {  // 키보드(메뉴 키 / Shift+F10)
        sel = hot ? HotSel() : KwSel();
        RECT rc = {};
        if (sel >= 0) { ListView_GetItemRect(lv, sel, &rc, LVIR_LABEL); pt = {rc.left + S(8), rc.bottom}; }
        else pt = {S(8), S(8)};
        ClientToScreen(lv, &pt);
    } else {
        pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        POINT cp = pt;
        ScreenToClient(lv, &cp);
        LVHITTESTINFO ht = {};
        ht.pt = cp;
        sel = ListView_HitTest(lv, &ht);
        if (sel >= 0) ListView_SetItemState(lv, sel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED)
        else ListView_SetItemState(lv, -1, 0, LVIS_SELECTED);  // 빈 곳 우클릭: 선택 해제
    }
    bool fav = false;
    if (sel >= 0) {
        if (hot && sel < (int)g_hrows.size()) fav = g_hrows[sel].node->favorite;
        else if (!hot && sel < (int)g_work.keywords.size()) fav = g_work.keywords[sel].favorite;
    }
    HMENU menu = CreatePopupMenu();
    if (hot) {
        AppendMenuW(menu, MF_STRING, CTX_ADD_ITEM, WTr(L"항목 추가", L"Add Item"));
        AppendMenuW(menu, MF_STRING, CTX_ADD_FOLDER, WTr(L"폴더 추가", L"Add Folder"));
    } else {
        AppendMenuW(menu, MF_STRING, CTX_ADD_ITEM, WTr(L"항목 추가", L"Add Item"));
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const UINT en = (sel >= 0) ? MF_ENABLED : MF_GRAYED;
    if (hot) {
        AppendMenuW(menu, MF_STRING | en, CTX_UP, WTr(L"위로", L"Move Up"));
        AppendMenuW(menu, MF_STRING | en, CTX_DOWN, WTr(L"아래로", L"Move Down"));
    }
    AppendMenuW(menu, MF_STRING | en, CTX_DELETE, WTr(L"삭제", L"Delete"));
    AppendMenuW(menu, MF_STRING | en, CTX_FAV,
                fav ? WTr(L"즐겨찾기 해제", L"Remove Favorite") : WTr(L"즐겨찾기 추가", L"Add Favorite"));
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hSettings, nullptr);
    DestroyMenu(menu);
    PostMessageW(g_hSettings, WM_NULL, 0, 0);
    switch (cmd) {
    case CTX_ADD_ITEM: if (hot) AddHot(false); else AddKw(); break;
    case CTX_ADD_FOLDER: AddHot(true); break;
    case CTX_UP: MoveHotStep(-1); break;
    case CTX_DOWN: MoveHotStep(1); break;
    case CTX_DELETE: if (hot) DelHot(); else DelKw(); break;
    case CTX_FAV: if (hot) ToggleHotFav(); else ToggleKwFav(); break;
    }
}

// --- 단축키 단일 문자 입력 박스 (기존 값 지우지 않고 바로 덮어쓰기) ----------------
static LRESULT CALLBACK SingleKeyEditProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_CHAR && w >= 32 && w != 127) {
        wchar_t ch = (wchar_t)w;
        if (ch == L' ') { MessageBeep(MB_OK); return 0; }
        wchar_t buf[2] = {ch, 0};
        SetWindowTextW(h, buf);
        SendMessageW(h, EM_SETSEL, 1, 1);
        return 0;
    }
    return DefSubclassProc(h, m, w, l);
}

// --- 즐겨찾기 호출 키 캡처 박스 (Tab, Space, 단일 문자 지원) --------------------
static LRESULT CALLBACK FavKeyEditProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    switch (m) {
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS;
    case WM_KEYDOWN:
        if (w == VK_TAB) {
            SetWindowTextW(h, L"Tab");
            SendMessageW(h, EM_SETSEL, 3, 3);
            return 0;
        }
        if (w == VK_SPACE) {
            SetWindowTextW(h, L"Space");
            SendMessageW(h, EM_SETSEL, 5, 5);
            return 0;
        }
        break;
    case WM_CHAR:
        if (w == VK_TAB || w == VK_SPACE) return 0;
        if (w >= 32 && w != 127) {
            wchar_t buf[2] = {(wchar_t)w, 0};
            SetWindowTextW(h, buf);
            SendMessageW(h, EM_SETSEL, 1, 1);
            return 0;
        }
        return 0;
    case WM_PASTE: case WM_CUT: case WM_CONTEXTMENU:
        return 0;
    }
    return DefSubclassProc(h, m, w, l);
}

// --- 프로그램 탭: 단축키 캡처 박스 ----------------------------------------------
static LRESULT CALLBACK HkEditProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    switch (m) {
    case WM_SETFOCUS:
        SetHotkeyCaptureMode(true);
        break;
    case WM_KILLFOCUS:
        SetHotkeyCaptureMode(false);
        break;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: {
        UINT vk = (UINT)w;
        if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN) return 0;
        UINT mods = 0;
        if (GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
        if (GetKeyState(VK_MENU) & 0x8000) mods |= MOD_ALT;
        if (GetKeyState(VK_SHIFT) & 0x8000) mods |= MOD_SHIFT;
        if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) mods |= MOD_WIN;
        if (VkName(vk).empty() || !mods) { MessageBeep(MB_OK); return 0; }
        if (IsWindowsDefaultHotkey(mods, vk)) {
            MessageBeep(MB_ICONWARNING);
            MessageBoxW(g_hSettings, L"윈도우 기본 단축키와 겹치는 키는 사용할 수 없습니다.", L"mkRun", MB_OK | MB_ICONWARNING);
            return 0;
        }
        SetWindowTextW(h, FormatHotkey(mods, vk).c_str());
        return 0;
    }
    case WM_CHAR: case WM_SYSCHAR: case WM_KEYUP: case WM_SYSKEYUP:
    case WM_CONTEXTMENU: case WM_PASTE: case WM_CUT:
        return 0;
    }
    return DefSubclassProc(h, m, w, l);
}

// --- 저장 -----------------------------------------------------------------------
static bool CheckCommands(const Node& n, std::wstring& bad) {
    for (auto& c : n.children) {
        if (!c.folder && Trim(c.command).empty()) { bad = c.name; return false; }
        if (!CheckCommands(c, bad)) return false;
    }
    return true;
}

static bool CheckKeywords(std::wstring& bad) {
    for (auto& k : g_work.keywords)
        if (Trim(k.command).empty()) { bad = k.keyword; return false; }
    return true;
}

// 프로그램 탭 입력값을 작업 사본(g_work)에 반영 (탭 이동 / 확인 공통). 잘못된 값이 있으면 안내 후 false
static bool CollectProgramSettings() {
    CloseInlineEdit(true);
    UINT m, v;
    std::wstring hk = Trim(GetText(g_edHotkey));
    if (!ParseHotkey(hk, m, v)) {
        MessageBoxW(g_hSettings, L"글로벌 핫키가 올바르지 않습니다. (예: Alt+Q)", L"mkRun", MB_OK | MB_ICONWARNING);
        return false;
    }
    if (IsWindowsDefaultHotkey(m, v)) {
        MessageBoxW(g_hSettings, L"윈도우 기본 단축키와 겹치는 키는 사용할 수 없습니다.", L"mkRun", MB_OK | MB_ICONWARNING);
        return false;
    }
    std::wstring mhk = Trim(GetText(g_edMenuHotkey));
    if (mhk.size() != 1) {
        MessageBoxW(g_hSettings, L"메뉴 핫키 호출 키는 1글자로 입력해 주세요. (기본: 0)", L"mkRun", MB_OK | MB_ICONWARNING);
        return false;
    }
    std::wstring fhk = Trim(GetText(g_edFavHotkey));
    if (fhk.empty()) fhk = L"Tab";

    g_work.runOnStartup = Button_GetCheck(g_chkStart) == BST_CHECKED;
    g_work.showFavoritesOnLaunch = Button_GetCheck(g_chkShowFav) == BST_CHECKED;
    g_work.globalHotkey = FormatHotkey(m, v);
    g_work.menuHotkey = mhk;
    g_work.favHotkey = fhk;
    return true;
}

// [확인]: 작업 사본 전체를 검사한 뒤 적용하고 파일에 저장
static bool ApplySettings() {
    CloseInlineEdit(true);
    std::wstring bad;
    if (!CheckCommands(g_work.root, bad)) {
        MessageBoxW(g_hSettings, (L"명령이 비어 있는 핫키 항목이 있습니다: " + bad).c_str(), L"mkRun", MB_OK | MB_ICONWARNING);
        return false;
    }
    if (!CheckKeywords(bad)) {
        MessageBoxW(g_hSettings, (L"명령이 비어 있는 키워드가 있습니다: " + bad).c_str(), L"mkRun", MB_OK | MB_ICONWARNING);
        return false;
    }
    if (!CollectProgramSettings()) return false;

    HideLauncher();
    UnbindGlobalHotkey();
    if (!BindGlobalHotkey(g_work.globalHotkey)) {
        MessageBoxW(g_hSettings, L"단축키를 등록할 수 없습니다. 다른 프로그램이 사용 중일 수 있습니다.\n이전 단축키를 유지합니다.",
                    L"mkRun", MB_OK | MB_ICONWARNING);
        g_work.globalHotkey = g_cfg.globalHotkey;
        if (!BindGlobalHotkey(g_work.globalHotkey)) BindGlobalHotkey(L"Alt+Q");
        SetWindowTextW(g_edHotkey, g_work.globalHotkey.c_str());
    }
    g_cfg = g_work;
    if (!SaveConfig())
        MessageBoxW(g_hSettings, L"설정 파일을 저장하지 못했습니다.", L"mkRun", MB_OK | MB_ICONERROR);
    SetStartup(g_cfg.runOnStartup);
    CaptureOrigHotkeys(g_work.root);
    InvalidateRect(g_lvHot, nullptr, TRUE);
    return true;
}

static void DoExport() {
    wchar_t path[MAX_PATH] = L"settings.json";
    OPENFILENAMEW ofn = {sizeof(ofn)};
    ofn.hwndOwner = g_hSettings;
    ofn.lpstrFilter = L"JSON 파일 (*.json)\0*.json\0모든 파일 (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"json";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return;
    if (!SaveConfigTo(g_cfg, path))
        MessageBoxW(g_hSettings, L"설정 파일을 내보내지 못했습니다.", L"mkRun", MB_OK | MB_ICONERROR);
    else
        MessageBoxW(g_hSettings, L"설정을 내보냈습니다.", L"mkRun", MB_OK | MB_ICONINFORMATION);
}

static void DoImport() {
    wchar_t path[MAX_PATH] = {};
    OPENFILENAMEW ofn = {sizeof(ofn)};
    ofn.hwndOwner = g_hSettings;
    ofn.lpstrFilter = L"JSON 파일 (*.json)\0*.json\0모든 파일 (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;

    Config loaded;
    if (!LoadConfigFrom(path, loaded)) {
        MessageBoxW(g_hSettings, L"설정 파일을 읽을 수 없습니다. 올바른 settings.json 파일인지 확인해 주세요.", L"mkRun", MB_OK | MB_ICONERROR);
        return;
    }

    HideLauncher();
    UnbindGlobalHotkey();
    if (!BindGlobalHotkey(loaded.globalHotkey)) {
        MessageBoxW(g_hSettings, L"가져온 설정의 글로벌 핫키를 등록할 수 없어 기본값(Alt+Q)을 시도합니다.", L"mkRun", MB_OK | MB_ICONWARNING);
        if (!BindGlobalHotkey(L"Alt+Q")) BindGlobalHotkey(g_cfg.globalHotkey);
        else loaded.globalHotkey = L"Alt+Q";
    }
    g_cfg = loaded;
    g_work = loaded;
    CaptureOrigHotkeys(g_work.root);
    if (!SaveConfig())
        MessageBoxW(g_hSettings, L"프로그램 설정 파일을 덮어쓰지 못했습니다.", L"mkRun", MB_OK | MB_ICONERROR);
    SetStartup(g_cfg.runOnStartup);

    Button_SetCheck(g_chkStart, g_work.runOnStartup ? BST_CHECKED : BST_UNCHECKED);
    Button_SetCheck(g_chkShowFav, g_work.showFavoritesOnLaunch ? BST_CHECKED : BST_UNCHECKED);
    SetWindowTextW(g_edHotkey, g_work.globalHotkey.c_str());
    SetWindowTextW(g_edMenuHotkey, g_work.menuHotkey.c_str());
    SetWindowTextW(g_edFavHotkey, g_work.favHotkey.empty() ? L"Tab" : g_work.favHotkey.c_str());
    Button_SetCheck(g_btnLangKo, g_work.lang == L"en" ? BST_UNCHECKED : BST_CHECKED);
    Button_SetCheck(g_btnLangEn, g_work.lang == L"en" ? BST_CHECKED : BST_UNCHECKED);
    InvalidateRect(g_btnBorderClr, nullptr, TRUE);
    InvalidateRect(g_btnBgClr, nullptr, TRUE);
    RefreshHot(L"");
    RefreshKw(-1);
    MessageBoxW(g_hSettings, WTr(L"설정을 가져왔습니다.", L"Settings imported."), L"mkRun", MB_OK | MB_ICONINFORMATION);
}

static void SetLanguage(const wchar_t* lang) {
    if (g_work.lang == lang) return;
    g_work.lang = lang;
    g_cfg.lang = lang;
    g_keepWork = true;
    DestroyWindow(g_hSettings);
    OpenSettings(2);
    g_keepWork = false;
}

static void PickColor(COLORREF& col, HWND btn) {
    static COLORREF cust[16] = {};
    CHOOSECOLORW cc = {sizeof(cc)};
    cc.hwndOwner = g_hSettings;
    cc.rgbResult = col;
    cc.lpCustColors = cust;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (ChooseColorW(&cc)) {
        col = cc.rgbResult;
        InvalidateRect(btn, nullptr, TRUE);
    }
}

// --- 창 생성 --------------------------------------------------------------------
static void BuildSettingsUI() {
    g_hTab = Mk(-1, WC_TABCONTROLW, L"", WS_VISIBLE | WS_TABSTOP, 8, 8, 534, 26, IDC_TAB);
    const wchar_t* names[4] = {
        WTr(L"메뉴 핫키", L"Menu Hotkeys"),
        WTr(L"키워드", L"Keywords"),
        WTr(L"프로그램", L"Program"),
        WTr(L"도움말", L"Help")
    };
    for (int i = 0; i < 4; i++) {
        TCITEMW ti = {};
        ti.mask = TCIF_TEXT;
        ti.pszText = const_cast<wchar_t*>(names[i]);
        TabCtrl_InsertItem(g_hTab, i, &ti);
    }
    const DWORD LVST = LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_BORDER | WS_TABSTOP;
    const DWORD EDST = ES_AUTOHSCROLL | WS_TABSTOP;
    const DWORD BTN = BS_PUSHBUTTON | WS_TABSTOP;

    g_imlFavState = CreateFavStateImageList();

    // ---- 페이지 0: 메뉴 핫키 ----
    g_lvHot = Mk(0, WC_LISTVIEWW, L"", LVST | LVS_SHAREIMAGELISTS, 18, 44, 514, 380, IDC_LVHOT);
    ListView_SetExtendedListViewStyle(g_lvHot, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
    g_imlHot = GetSystemSmallImageList();
    ListView_SetImageList(g_lvHot, g_imlHot, LVSIL_SMALL);
    if (g_imlFavState) ListView_SetImageList(g_lvHot, g_imlFavState, LVSIL_STATE);
    SetWindowSubclass(g_lvHot, LvScrollProc, 4, 0);
    DragAcceptFiles(g_lvHot, TRUE);
    AddCol(g_lvHot, 0, WTr(L"항목", L"Item"), 230);
    AddCol(g_lvHot, 1, WTr(L"핫키", L"Key"), 54);
    AddCol(g_lvHot, 2, WTr(L"명령", L"Command"), 210);
    Mk(0, L"BUTTON", WTr(L"항목 추가", L"Add Item"), BTN, 18, 432, 90, 28, IDC_ADDITEM);
    Mk(0, L"BUTTON", WTr(L"폴더 추가", L"Add Folder"), BTN, 114, 432, 90, 28, IDC_ADDFOLDER);
    Mk(0, L"BUTTON", L"▲", BTN, 278, 432, 28, 28, IDC_HOTUP);
    Mk(0, L"BUTTON", L"▼", BTN, 312, 432, 28, 28, IDC_HOTDOWN);
    Mk(0, L"BUTTON", WTr(L"삭제", L"Delete"), BTN, 346, 432, 90, 28, IDC_DELH);
    Mk(0, L"BUTTON", WTr(L"즐겨찾기", L"Favorite"), BTN, 442, 432, 90, 28, IDC_FAVHOT);

    // ---- 페이지 1: 키워드 ----
    g_lvKw = Mk(1, WC_LISTVIEWW, L"", LVST, 18, 44, 514, 380, IDC_LVKW);
    ListView_SetExtendedListViewStyle(g_lvKw, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
    if (g_imlFavState) ListView_SetImageList(g_lvKw, g_imlFavState, LVSIL_STATE);
    SetWindowSubclass(g_lvKw, LvScrollProc, 5, 0);
    DragAcceptFiles(g_lvKw, TRUE);
    AddCol(g_lvKw, 0, WTr(L"키워드", L"Keyword"), 150);
    AddCol(g_lvKw, 1, WTr(L"명령", L"Command"), 344);
    Mk(1, L"BUTTON", WTr(L"항목 추가", L"Add Item"), BTN, 18, 432, 90, 28, IDC_KWADD);
    Mk(1, L"BUTTON", WTr(L"삭제", L"Delete"), BTN, 346, 432, 90, 28, IDC_KWDEL);
    Mk(1, L"BUTTON", WTr(L"즐겨찾기", L"Favorite"), BTN, 442, 432, 90, 28, IDC_KWFAV);

    // ---- 페이지 2: 프로그램 (좌: 카테고리 / 우: 세부 설정) ----
    g_lbCat = Mk(2, L"LISTBOX", L"", LBS_NOTIFY | WS_BORDER | WS_TABSTOP, 18, 44, 130, 400, IDC_LBCAT);
    SendMessageW(g_lbCat, LB_ADDSTRING, 0, (LPARAM)WTr(L"일반", L"General"));
    SendMessageW(g_lbCat, LB_ADDSTRING, 0, (LPARAM)WTr(L"외형", L"Appearance"));
    SendMessageW(g_lbCat, LB_SETCURSEL, 0, 0);

    // 카테고리 0: 일반
    HWND grp = MkCat(g_catGeneral, L"BUTTON", WTr(L"실행", L"Startup & Hotkeys"), BS_GROUPBOX, 158, 44, 374, 228, 0);
    g_chkStart = MkCat(g_catGeneral, L"BUTTON", WTr(L"윈도우 시작 시 실행", L"Run on Windows startup"), BS_AUTOCHECKBOX | WS_TABSTOP, 174, 72, 330, 22, IDC_CHKSTART);
    g_chkShowFav = MkCat(g_catGeneral, L"BUTTON", WTr(L"실행 시 즐겨찾기 표시", L"Show favorites on launch"), BS_AUTOCHECKBOX | WS_TABSTOP, 174, 100, 330, 22, IDC_CHKSHOWFAV);
    MkCat(g_catGeneral, L"STATIC", WTr(L"글로벌 핫키", L"Global Hotkey"), SS_LEFT, 174, 136, 150, 20, 0);
    g_edHotkey = MkCat(g_catGeneral, L"EDIT", L"", ES_AUTOHSCROLL | ES_CENTER | WS_TABSTOP, 334, 132, 160, 24, IDC_EDHOTKEY, WS_EX_CLIENTEDGE);
    SetWindowSubclass(g_edHotkey, HkEditProc, 2, 0);
    MkCat(g_catGeneral, L"STATIC", WTr(L"메뉴 핫키 호출 키", L"Menu Trigger Key"), SS_LEFT, 174, 172, 150, 20, 0);
    g_edMenuHotkey = MkCat(g_catGeneral, L"EDIT", L"", ES_AUTOHSCROLL | ES_CENTER | WS_TABSTOP, 334, 168, 160, 24, IDC_EDMENUHOTKEY, WS_EX_CLIENTEDGE);
    SendMessageW(g_edMenuHotkey, EM_LIMITTEXT, 1, 0);
    SetWindowSubclass(g_edMenuHotkey, SingleKeyEditProc, 7, 0);
    MkCat(g_catGeneral, L"STATIC", WTr(L"즐겨찾기 호출 키", L"Favorites Trigger Key"), SS_LEFT, 174, 208, 150, 20, 0);
    g_edFavHotkey = MkCat(g_catGeneral, L"EDIT", L"", ES_AUTOHSCROLL | ES_CENTER | WS_TABSTOP, 334, 204, 160, 24, IDC_EDFAVHOTKEY, WS_EX_CLIENTEDGE);
    SetWindowSubclass(g_edFavHotkey, FavKeyEditProc, 10, 0);
    SetWindowPos(grp, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    HWND grpData = MkCat(g_catGeneral, L"BUTTON", WTr(L"설정 데이터", L"Settings Data"), BS_GROUPBOX, 158, 282, 374, 76, 0);
    MkCat(g_catGeneral, L"BUTTON", WTr(L"내보내기", L"Export"), BTN, 174, 310, 110, 28, IDC_EXPORT);
    MkCat(g_catGeneral, L"BUTTON", WTr(L"가져오기", L"Import"), BTN, 294, 310, 110, 28, IDC_IMPORT);
    SetWindowPos(grpData, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    HWND grpLang = MkCat(g_catGeneral, L"BUTTON", WTr(L"언어", L"Language"), BS_GROUPBOX, 158, 368, 374, 76, 0);
    g_btnLangKo = MkCat(g_catGeneral, L"BUTTON", L"한국어", BS_AUTORADIOBUTTON | BS_PUSHLIKE | WS_GROUP | WS_TABSTOP, 174, 396, 110, 28, IDC_LANGKO);
    g_btnLangEn = MkCat(g_catGeneral, L"BUTTON", L"English", BS_AUTORADIOBUTTON | BS_PUSHLIKE | WS_TABSTOP, 294, 396, 110, 28, IDC_LANGEN);
    SetWindowPos(grpLang, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    // 카테고리 1: 외형
    HWND grpApp = MkCat(g_catAppearance, L"BUTTON", WTr(L"색 변경", L"Colors"), BS_GROUPBOX, 158, 44, 374, 120, 0);
    MkCat(g_catAppearance, L"STATIC", WTr(L"외곽선", L"Border Color"), SS_LEFT, 174, 80, 140, 20, 0);
    g_btnBorderClr = MkCat(g_catAppearance, L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 334, 76, 80, 24, IDC_BTNBORDERCLR);
    MkCat(g_catAppearance, L"STATIC", WTr(L"배경", L"Background Color"), SS_LEFT, 174, 118, 140, 20, 0);
    g_btnBgClr = MkCat(g_catAppearance, L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 334, 114, 80, 24, IDC_BTNBGCLR);
    SetWindowPos(grpApp, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    // ---- 페이지 3: 도움말 ----
    const wchar_t* helpKo =
        L"[기본 사용법]\r\n"
        L"• 글로벌 핫키(기본: Alt+Q)를 누르면 런처 입력창이 열립니다.\r\n"
        L"• 키워드를 입력하고 Enter를 누르면 연결된 프로그램/URL이 실행됩니다.\r\n"
        L"• 메뉴 핫키 호출 키(기본: 0)를 입력하면 계층형 메뉴가 열립니다.\r\n"
        L"• 즐겨찾기 호출 키(기본: Tab)를 누르면 즐겨찾기 목록이 열립니다.\r\n"
        L"• ESC 또는 최상위에서 ← / Backspace를 누르면 메뉴가 닫힙니다.\r\n"
        L"• 트레이 아이콘 우클릭으로 설정 창 열기 및 종료가 가능합니다.\r\n\r\n"
        L"[설정 창]\r\n"
        L"• 확인: 저장하고 닫기 / 취소: 변경 사항을 버리고 닫기\r\n"
        L"• 목록에서 우클릭하면 추가 / 삭제 / 즐겨찾기 메뉴가 열립니다.\r\n\r\n"
        L"[메뉴 핫키]\r\n"
        L"• 항목 추가/폴더 추가: 이름 New 로 추가되고 바로 이름 편집이 시작됩니다. 핫키는 위 항목의 다음 키로 자동 배정됩니다.\r\n"
        L"• 추가 위치: 폴더 선택 → 그 하위 / 항목 선택 → 바로 아래(같은 레벨) / 선택 없음 → 최상위 맨 끝\r\n"
        L"• 셀 더블클릭 또는 F2로 직접 수정(Tab / Shift+Tab: 다음/이전 칸), Insert 키로 추가, Delete 키로 삭제, 드래그로 순서/폴더 이동이 가능합니다.\r\n"
        L"• 파일이나 폴더를 목록에 끌어다 놓으면 이름과 경로가 채워진 항목이 추가됩니다.\r\n"
        L"• 폴더 이름 1열 더블클릭 또는 ← / → 키로 폴더를 접고 펼칠 수 있습니다.\r\n\r\n"
        L"[키워드]\r\n"
        L"• 항목 추가: 키워드 New 가 추가되고 바로 편집이 시작됩니다.\r\n"
        L"• 키워드의 첫 글자는 숫자로 시작할 수 없습니다.\r\n"
        L"• 셀 더블클릭 또는 F2로 수정(Tab: 다음 칸), Insert 키로 추가, Delete 키로 삭제, 드래그로 순서 변경이 가능합니다.\r\n"
        L"• 파일이나 폴더를 목록에 끌어다 놓으면 키워드(파일명)와 경로가 채워진 항목이 추가됩니다. 숫자로 시작하면 앞에 _ 가 붙습니다.\r\n"
        L"• 명령 예: chrome.exe, C:\\Tools\\app.exe -arg, https://example.com";
    const wchar_t* helpEn =
        L"[Basic Usage]\r\n"
        L"• Press the Global Hotkey (default: Alt+Q) to open the launcher.\r\n"
        L"• Type a keyword and press Enter to launch the command or URL.\r\n"
        L"• Type the Menu Trigger Key (default: 0) to open the cascading hotkey menu.\r\n"
        L"• Press the Favorites Trigger Key (default: Tab) to toggle the favorites list.\r\n"
        L"• Press ESC or Left/Backspace at the root menu to close and reset.\r\n"
        L"• Right-click the tray icon to open Settings or exit mkRun.\r\n\r\n"
        L"[Settings Window]\r\n"
        L"• OK saves and closes / Cancel discards changes and closes.\r\n"
        L"• Right-click a list to open the Add / Delete / Favorite menu.\r\n\r\n"
        L"[Menu Hotkeys]\r\n"
        L"• Add Item / Add Folder: created as \"New\" and its name is edited right away. The key is auto-assigned as the next key after the item above.\r\n"
        L"• Placement: folder selected -> inside it / item selected -> right below it / nothing selected -> end of the top level\r\n"
        L"• Double-click a cell or press F2 to edit inline (Tab / Shift+Tab: next/previous cell), Insert to add, Delete to remove, drag to reorder/move.\r\n"
        L"• Drop files or folders onto the list to add items filled with their name and path.\r\n"
        L"• Double-click a folder name or press Left/Right to collapse/expand.\r\n\r\n"
        L"[Keywords]\r\n"
        L"• Add Item: a keyword \"New\" is created and edited right away.\r\n"
        L"• Keywords cannot start with a digit.\r\n"
        L"• Double-click a cell or press F2 to edit inline (Tab: next cell), Insert to add, Delete to remove, drag to reorder.\r\n"
        L"• Drop files or folders onto the list to add keywords (file name) with their path. A leading digit gets a _ prefix.\r\n"
        L"• Examples: chrome.exe, C:\\Tools\\app.exe -arg, https://example.com";
    Mk(3, L"EDIT", WTr(helpKo, helpEn), WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
       18, 44, 514, 424, IDC_EDHELP);

    // ---- 공통 하단 버튼 ----
    Mk(-1, L"BUTTON", WTr(L"확인", L"OK"), BTN | WS_VISIBLE, 350, 482, 90, 28, IDC_OK);
    Mk(-1, L"BUTTON", WTr(L"취소", L"Cancel"), BTN | WS_VISIBLE, 452, 482, 90, 28, IDC_CANCEL);

    // 글꼴 적용
    EnumChildWindows(g_hSettings, [](HWND c, LPARAM) -> BOOL { SendMessageW(c, WM_SETFONT, (WPARAM)g_fontUI, TRUE); return TRUE; }, 0);

    // 값 채우기
    Button_SetCheck(g_chkStart, g_work.runOnStartup ? BST_CHECKED : BST_UNCHECKED);
    Button_SetCheck(g_chkShowFav, g_work.showFavoritesOnLaunch ? BST_CHECKED : BST_UNCHECKED);
    SetWindowTextW(g_edHotkey, g_work.globalHotkey.c_str());
    SetWindowTextW(g_edMenuHotkey, g_work.menuHotkey.c_str());
    SetWindowTextW(g_edFavHotkey, g_work.favHotkey.empty() ? L"Tab" : g_work.favHotkey.c_str());
    Button_SetCheck(g_btnLangKo, g_work.lang == L"en" ? BST_UNCHECKED : BST_CHECKED);
    Button_SetCheck(g_btnLangEn, g_work.lang == L"en" ? BST_CHECKED : BST_UNCHECKED);
    RefreshHot(L"");
    RefreshKw(-1);
}

static LRESULT CALLBACK SettingsProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE:
        g_hSettings = h;
        BuildSettingsUI();
        return 0;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_OK: if (ApplySettings()) DestroyWindow(h); break;   // 저장 후 닫기
        case IDC_CANCEL: DestroyWindow(h); break;                     // 변경 사항을 버리고 닫기
        case IDC_ADDITEM: AddHot(false); break;
        case IDC_ADDFOLDER: AddHot(true); break;
        case IDC_HOTUP: MoveHotStep(-1); break;
        case IDC_HOTDOWN: MoveHotStep(1); break;
        case IDC_DELH: DelHot(); break;
        case IDC_FAVHOT: ToggleHotFav(); break;
        case IDC_KWADD: AddKw(); break;
        case IDC_KWDEL: DelKw(); break;
        case IDC_KWFAV: ToggleKwFav(); break;
        case IDC_EXPORT: DoExport(); break;
        case IDC_IMPORT: DoImport(); break;
        case IDC_BTNBORDERCLR: PickColor(g_work.borderColor, g_btnBorderClr); break;
        case IDC_BTNBGCLR: PickColor(g_work.bgColor, g_btnBgClr); break;
        case IDC_LANGKO: SetLanguage(L"ko"); break;
        case IDC_LANGEN: SetLanguage(L"en"); break;
        case IDC_LBCAT:
            if (HIWORD(w) == LBN_SELCHANGE) SwitchCat((int)SendMessageW(g_lbCat, LB_GETCURSEL, 0, 0));
            break;
        }
        return 0;
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT* ds = (DRAWITEMSTRUCT*)l;
        if (ds->CtlID == IDC_BTNBORDERCLR || ds->CtlID == IDC_BTNBGCLR) {
            COLORREF col = (ds->CtlID == IDC_BTNBORDERCLR) ? g_work.borderColor : g_work.bgColor;
            HBRUSH br = CreateSolidBrush(col);
            FillRect(ds->hDC, &ds->rcItem, br);
            DeleteObject(br);
            HBRUSH fb = CreateSolidBrush(RGB(120, 120, 120));
            FrameRect(ds->hDC, &ds->rcItem, fb);
            DeleteObject(fb);
            return TRUE;
        }
        break;
    }
    case WM_CONTEXTMENU: {
        HWND src = (HWND)w;
        if (src == g_lvHot || src == g_lvKw) { ShowListContextMenu(src, l); return 0; }
        break;
    }
    case WM_NOTIFY: {
        NMHDR* nh = (NMHDR*)l;
        if (nh->idFrom == IDC_TAB && nh->code == TCN_SELCHANGING)
            return CollectProgramSettings() ? FALSE : TRUE;  // 탭 이동 전 입력값 반영 (잘못된 값이면 이동 취소)
        if (nh->idFrom == IDC_TAB && nh->code == TCN_SELCHANGE) SwitchTab(TabCtrl_GetCurSel(g_hTab));
        else if (nh->idFrom == IDC_LVHOT) {
            if (nh->code == NM_CUSTOMDRAW) {
                NMLVCUSTOMDRAW* cd = (NMLVCUSTOMDRAW*)l;
                if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) return CDRF_NOTIFYSUBITEMDRAW;
                if (cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
                    int row = (int)cd->nmcd.dwItemSpec;
                    if (cd->iSubItem == 1 && row >= 0 && row < (int)g_hrows.size() && IsHotkeyChanged(g_hrows[row].node))
                        cd->clrTextBk = RGB(255, 200, 200);
                    else
                        cd->clrTextBk = CLR_DEFAULT;
                    return CDRF_NEWFONT;
                }
                return CDRF_DODEFAULT;
            } else if (nh->code == LVN_GETDISPINFOW) {
                NMLVDISPINFOW* di = (NMLVDISPINFOW*)l;
                if ((di->item.mask & LVIF_IMAGE) && di->item.iItem >= 0 && di->item.iItem < (int)g_hrows.size()) {
                    const Node* n = g_hrows[di->item.iItem].node;
                    int ix = GetCommandIconIndex(n->command, n->folder);
                    di->item.iImage = ix >= 0 ? ix : I_IMAGENONE;
                }
            } else if (nh->code == NM_DBLCLK) {
                NMITEMACTIVATE* nm = (NMITEMACTIVATE*)l;
                if (nm->iItem >= 0 && nm->iItem < (int)g_hrows.size()) {
                    if (nm->iSubItem == 0 && g_hrows[nm->iItem].node->folder) ToggleHot(nm->iItem, -1);
                    else StartInlineEdit(g_lvHot, nm->iItem, nm->iSubItem);
                }
            } else if (nh->code == LVN_BEGINDRAG) {
                NMLISTVIEW* nlv = (NMLISTVIEW*)l;
                if (nlv->iItem >= 0 && nlv->iItem < (int)g_hrows.size()) {
                    CloseInlineEdit(true);
                    g_dragLv = g_lvHot;
                    g_dragRow = nlv->iItem;
                    g_dropRow = -1;
                    SetCapture(g_lvHot);
                }
            } else if (nh->code == LVN_KEYDOWN) {
                WORD vk = ((NMLVKEYDOWN*)l)->wVKey;
                if (vk == VK_RIGHT) ToggleHot(HotSel(), 1);
                else if (vk == VK_LEFT) ToggleHot(HotSel(), 0);
                else if (vk == VK_F2) StartInlineEdit(g_lvHot, HotSel(), 0);
                else if (vk == VK_INSERT) AddHot(false);
                else if (vk == VK_DELETE) DelHot();
            }
        } else if (nh->idFrom == IDC_LVKW) {
            if (nh->code == NM_DBLCLK) {
                NMITEMACTIVATE* nm = (NMITEMACTIVATE*)l;
                if (nm->iItem >= 0) StartInlineEdit(g_lvKw, nm->iItem, nm->iSubItem);
            } else if (nh->code == LVN_BEGINDRAG) {
                NMLISTVIEW* nlv = (NMLISTVIEW*)l;
                if (nlv->iItem >= 0 && nlv->iItem < (int)g_work.keywords.size()) {
                    CloseInlineEdit(true);
                    g_dragLv = g_lvKw;
                    g_dragRow = nlv->iItem;
                    g_dropRow = -1;
                    SetCapture(g_lvKw);
                }
            } else if (nh->code == LVN_KEYDOWN) {
                WORD vk = ((NMLVKEYDOWN*)l)->wVKey;
                if (vk == VK_F2) StartInlineEdit(g_lvKw, KwSel(), 0);
                else if (vk == VK_INSERT) AddKw();
                else if (vk == VK_DELETE) DelKw();
            }
        }
        return 0;
    }
    case WM_CLOSE:
        CloseInlineEdit(true);
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        EndDrag(false);
        g_edInline = nullptr; g_inlineLv = nullptr; g_inlineRow = -1; g_inlineCol = -1; g_inlineBusy = false;
        SetHotkeyCaptureMode(false);
        g_imlHot = nullptr;
        if (g_imlFavState) { ImageList_Destroy(g_imlFavState); g_imlFavState = nullptr; }
        g_hSettings = nullptr;
        for (auto& p : g_pages) p.clear();
        g_catGeneral.clear();
        g_catAppearance.clear();
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

void OpenSettings(int tab) {
    HideLauncher();
    const bool existed = (g_hSettings != nullptr);
    if (!existed) {
        if (!g_keepWork) { g_work = g_cfg; CaptureOrigHotkeys(g_work.root); }
        POINT pt; GetCursorPos(&pt);
        MONITORINFO mi = {sizeof(mi)};
        GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY), &mi);
        DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        RECT r = {0, 0, S(550), S(522)};
        AdjustWindowRectEx(&r, style, FALSE, 0);
        int w = r.right - r.left, h = r.bottom - r.top;
        int x = (mi.rcWork.left + mi.rcWork.right - w) / 2, y = (mi.rcWork.top + mi.rcWork.bottom - h) / 2;
        CreateWindowExW(0, L"mkRunSettings", WTr(L"mkRun 설정", L"mkRun Settings"), style, x, y, w, h, nullptr, nullptr, g_hInst, nullptr);
    }
    if (!g_hSettings) return;
    // 이미 열려 있는 상태에서 다른 탭으로 옮길 때도 입력값 반영 (잘못된 값이면 현재 탭 유지)
    if (existed && TabCtrl_GetCurSel(g_hTab) != tab && !CollectProgramSettings()) tab = TabCtrl_GetCurSel(g_hTab);
    TabCtrl_SetCurSel(g_hTab, tab);
    SwitchTab(tab);
    ShowWindow(g_hSettings, IsIconic(g_hSettings) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(g_hSettings);
    if (tab == 0) SetFocus(g_lvHot);
    else if (tab == 1) SetFocus(g_lvKw);
}


// ----------------------------------------------------------------------------
//  초기화: 설정 창 클래스 등록
// ----------------------------------------------------------------------------
bool Settings_Init(HINSTANCE hInst) {
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = g_icoBig;
    wc.hIconSm = g_icoSmall;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpfnWndProc = SettingsProc;
    wc.lpszClassName = L"mkRunSettings";
    return RegisterClassExW(&wc) != 0;
}
