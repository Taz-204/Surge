#ifdef _WIN32

#include "gui/GuiApp.h"

#include "scripting/VMManager.h"

#include <commctrl.h>
#include <commdlg.h>

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace vortex::gui {
namespace {

using scripting::CapabilitySet;
using scripting::LogLevel;
using scripting::ScriptError;
using scripting::ScriptId;
using scripting::ScriptState;
using scripting::VMConfig;
using scripting::VMManager;
using scripting::toString;

constexpr int kIdAttach = 1001;
constexpr int kIdExecute = 1002;
constexpr int kIdNew = 1003;
constexpr int kIdTabs = 1004;
constexpr int kIdEditor = 1005;
constexpr int kIdOutput = 1006;
constexpr int kMargin = 8;
constexpr int kButtonH = 28;
constexpr int kButtonW = 120;
constexpr const char* kWindowClass = "VortexScriptHostWindow";

// One open script tab. `id` is zero until the first Execute.
struct TabDoc {
    std::string title;       // name used for the VM script and tab label
    std::string text;        // source as last saved from the editor
    ScriptId id = 0;
    std::string loadedText;  // source the VM currently has for this script
};

HWND makeChild(HWND parent, HINSTANCE inst, const char* cls, const char* text, DWORD style, DWORD exStyle, int id) {
    return CreateWindowExA(exStyle, cls, text, style, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
}

std::string readControlText(HWND control) {
    const int len = GetWindowTextLengthA(control);
    std::vector<char> buf(static_cast<size_t>(len) + 1, '\0');
    GetWindowTextA(control, buf.data(), len + 1);
    return std::string(buf.data(), static_cast<size_t>(len));
}

// The edit control wants CRLF line endings; normalize bare LF.
std::string toEditText(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r')) {
            out += '\r';
        }
        out += s[i];
    }
    return out;
}

void appendLine(HWND edit, const std::string& text) {
    const int end = GetWindowTextLengthA(edit);
    SendMessageA(edit, EM_SETSEL, static_cast<WPARAM>(end), static_cast<LPARAM>(end));
    const std::string line = text + "\r\n";
    SendMessageA(edit, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(line.c_str()));
    SendMessageA(edit, EM_SCROLLCARET, 0, 0);
}

const char* levelName(LogLevel level) {
    switch (level) {
        case LogLevel::Info:  return "info ";
        case LogLevel::Warn:  return "warn ";
        case LogLevel::Error: return "error";
    }
    return "?    ";
}

bool readFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

class HostWindow {
public:
    explicit HostWindow(HINSTANCE inst) : inst_(inst), vm_(VMConfig{}) {
        vm_.setLogSink([this](uint64_t seq, LogLevel level, ScriptId id, std::string_view script,
                              std::string_view msg) {
            std::string line = "[" + std::to_string(seq) + "] " + levelName(level) + " " + std::string(script);
            if (id != 0) {
                line += " #" + std::to_string(id);
            }
            line += ": " + std::string(msg);
            appendLine(output_, line);
        });
        vm_.setErrorSink([this](const ScriptError& e) {
            appendLine(output_, "[error] " + e.script + " #" + std::to_string(e.id) + " (" +
                                    toString(e.phase) + "): " + e.message);
            if (!e.traceback.empty()) {
                appendLine(output_, e.traceback);
            }
        });
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        HostWindow* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTA*>(lp);
            self = static_cast<HostWindow*>(cs->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<HostWindow*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
        }
        return self ? self->handle(msg, wp, lp) : DefWindowProcA(hwnd, msg, wp, lp);
    }

private:
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_CREATE:
                onCreate();
                return 0;
            case WM_SIZE:
                layout(LOWORD(lp), HIWORD(lp));
                return 0;
            case WM_COMMAND:
                if (HIWORD(wp) == BN_CLICKED) {
                    onButton(LOWORD(wp));
                }
                return 0;
            case WM_NOTIFY: {
                const auto* hdr = reinterpret_cast<const NMHDR*>(lp);
                if (hdr->idFrom == kIdTabs && hdr->code == TCN_SELCHANGE) {
                    const int sel = TabCtrl_GetCurSel(tabs_);
                    if (sel >= 0 && sel != current_) {
                        selectTab(sel);
                    }
                }
                return 0;
            }
            case WM_DESTROY:
                if (mono_) {
                    DeleteObject(mono_);
                    mono_ = nullptr;
                }
                PostQuitMessage(0);
                return 0;
            default:
                return DefWindowProcA(hwnd_, msg, wp, lp);
        }
    }

    void onCreate() {
        const DWORD buttonStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON;
        attach_ = makeChild(hwnd_, inst_, "BUTTON", "Attach file...", buttonStyle, 0, kIdAttach);
        execute_ = makeChild(hwnd_, inst_, "BUTTON", "Execute", buttonStyle, 0, kIdExecute);
        newTab_ = makeChild(hwnd_, inst_, "BUTTON", "New tab", buttonStyle, 0, kIdNew);
        tabs_ = makeChild(hwnd_, inst_, WC_TABCONTROLA, "", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, kIdTabs);

        const DWORD editStyle = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | WS_HSCROLL |
                                ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_WANTRETURN;
        editor_ = makeChild(hwnd_, inst_, "EDIT", "", editStyle, WS_EX_CLIENTEDGE, kIdEditor);
        const DWORD outputStyle = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | WS_HSCROLL |
                                  ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY;
        output_ = makeChild(hwnd_, inst_, "EDIT", "", outputStyle, WS_EX_CLIENTEDGE, kIdOutput);

        mono_ = CreateFontA(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            FIXED_PITCH | FF_MODERN, "Consolas");
        HFONT ui = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        for (HWND h : {attach_, execute_, newTab_, tabs_}) {
            SendMessageA(h, WM_SETFONT, reinterpret_cast<WPARAM>(ui), TRUE);
        }
        for (HWND h : {editor_, output_}) {
            SendMessageA(h, WM_SETFONT, reinterpret_cast<WPARAM>(mono_), TRUE);
        }
        SendMessageA(editor_, EM_SETLIMITTEXT, static_cast<WPARAM>(0x7FFFFFFE), 0);
        SendMessageA(output_, EM_SETLIMITTEXT, static_cast<WPARAM>(0x7FFFFFFE), 0);

        addTab("script1.luau", "-- Write Luau here, then press Execute.\r\nvortex.log.info(\"hello\")\r\n");
        appendLine(output_, "Ready. Attach a .luau file, or write a script and press Execute.");

        RECT rc{};
        GetClientRect(hwnd_, &rc);
        layout(rc.right, rc.bottom);
    }

    void layout(int w, int h) {
        if (!tabs_) {
            return;
        }
        MoveWindow(attach_, kMargin, kMargin, kButtonW, kButtonH, TRUE);
        MoveWindow(execute_, kMargin + kButtonW + kMargin, kMargin, kButtonW, kButtonH, TRUE);
        MoveWindow(newTab_, kMargin + 2 * (kButtonW + kMargin), kMargin, kButtonW, kButtonH, TRUE);

        const int top = kMargin * 2 + kButtonH;
        const int bottom = h - kMargin;
        const int tabBottom = top + std::max(0, (bottom - top) * 6 / 10);

        RECT tabRc{kMargin, top, w - kMargin, tabBottom};
        MoveWindow(tabs_, tabRc.left, tabRc.top, tabRc.right - tabRc.left, tabRc.bottom - tabRc.top, TRUE);

        // Area inside the tab control where page content goes.
        RECT disp = tabRc;
        TabCtrl_AdjustRect(tabs_, FALSE, &disp);
        MoveWindow(editor_, disp.left, disp.top, disp.right - disp.left, disp.bottom - disp.top, TRUE);

        const int outTop = tabBottom + kMargin;
        MoveWindow(output_, kMargin, outTop, std::max(0, w - 2 * kMargin), std::max(0, bottom - outTop), TRUE);
    }

    void onButton(int id) {
        switch (id) {
            case kIdAttach:
                attach();
                break;
            case kIdExecute:
                execute();
                break;
            case kIdNew:
                newTab();
                break;
            default:
                break;
        }
    }

    void saveEditor() {
        if (current_ >= 0 && current_ < static_cast<int>(docs_.size())) {
            docs_[current_].text = readControlText(editor_);
        }
    }

    void setTabLabel(int index, const std::string& label) {
        std::string copy = label;
        TCITEMA item{};
        item.mask = TCIF_TEXT;
        item.pszText = copy.data();
        TabCtrl_SetItem(tabs_, index, &item);
    }

    void addTab(const std::string& title, const std::string& text) {
        saveEditor();
        TabDoc doc;
        doc.title = title;
        doc.text = text;
        docs_.push_back(doc);

        const int index = static_cast<int>(docs_.size()) - 1;
        std::string label = title;
        TCITEMA item{};
        item.mask = TCIF_TEXT;
        item.pszText = label.data();
        TabCtrl_InsertItem(tabs_, index, &item);
        selectTab(index);
    }

    void selectTab(int index) {
        saveEditor();
        current_ = index;
        TabCtrl_SetCurSel(tabs_, index);
        SetWindowTextA(editor_, toEditText(docs_[index].text).c_str());
    }

    void newTab() {
        const std::string title = "script" + std::to_string(docs_.size() + 1) + ".luau";
        addTab(title, "-- New script\r\n");
    }

    void attach() {
        char path[MAX_PATH] = {};
        OPENFILENAMEA ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd_;
        ofn.lpstrFilter = "Luau scripts (*.luau;*.lua)\0*.luau;*.lua\0All files (*.*)\0*.*\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameA(&ofn)) {
            return;
        }

        std::string text;
        if (!readFile(path, text)) {
            appendLine(output_, std::string("Cannot read ") + path);
            return;
        }
        const std::string full = path;
        const std::string name = full.substr(full.find_last_of("\\/") + 1);
        addTab(name, text);
        appendLine(output_, "Attached " + full);
    }

    void execute() {
        if (current_ < 0) {
            return;
        }
        saveEditor();
        TabDoc& doc = docs_[current_];

        if (doc.id == 0) {
            doc.id = vm_.load(doc.title, doc.text, CapabilitySet{"log"});
            doc.loadedText = doc.text;
        } else if (doc.text != doc.loadedText) {
            if (!vm_.reload(doc.id, doc.text)) {
                appendLine(output_, "Not run: the source did not compile. Fix it and press Execute again.");
                return;
            }
            doc.loadedText = doc.text;
        }

        const ScriptState state = vm_.run(doc.id);
        setTabLabel(current_, doc.title + "  [" + toString(state) + "]");
        appendLine(output_, "-- " + doc.title + " -> " + toString(state));
    }

    HINSTANCE inst_;
    VMManager vm_;
    HWND hwnd_ = nullptr;
    HWND attach_ = nullptr;
    HWND execute_ = nullptr;
    HWND newTab_ = nullptr;
    HWND tabs_ = nullptr;
    HWND editor_ = nullptr;
    HWND output_ = nullptr;
    HFONT mono_ = nullptr;
    std::vector<TabDoc> docs_;
    int current_ = -1;
};

}  // namespace

int runGui(HINSTANCE instance, int showCommand) {
    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_TAB_CLASSES;
    InitCommonControlsEx(&icc);

    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &HostWindow::WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(static_cast<INT_PTR>(COLOR_WINDOW + 1));
    wc.lpszClassName = kWindowClass;
    if (!RegisterClassExA(&wc)) {
        return 1;
    }

    HostWindow app(instance);
    HWND hwnd = CreateWindowExA(0, kWindowClass, "Vortex Script Host", WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, 980, 700, nullptr, nullptr, instance, &app);
    if (!hwnd) {
        return 1;
    }
    ShowWindow(hwnd, showCommand);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return static_cast<int>(msg.wParam);
}

}  // namespace vortex::gui

#endif  // _WIN32
