#include "UI/Login/GoogleSignIn.hpp"

// WebView2 is a Windows-only COM component. The whole file is guarded so a
// non-Windows build (or a build without the vendored SDK) still compiles and
// simply reports that the feature is unavailable, rather than failing to link.
#if defined(_WIN32) && defined(SYLPHIE_HAVE_WEBVIEW2)

// windows.h must come before imgui.h is nowhere near this file: there is no
// ImGui here at all. NOMINMAX / WIN32_LEAN_AND_MEAN are already defined by the
// project (Directory.Build.props), so the colliding macros are off before the
// includes below.
#include <windows.h>
#include <objbase.h>
#include <shlwapi.h>

#include <wrl.h>

#include <atomic>
#include <cwctype>
#include <thread>
#include <vector>

#include "UI/Login/WebView2Runtime.hpp"
#include "WebView2.h"
#include "WebView2EnvironmentOptions.h"

namespace sylphie::ui {

namespace {

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

/// The Growtopia hosts whose cookies carry the ltoken. The token is set as a
/// cookie scoped to the game's web domain after a successful sign-in; reading it
/// back out of the cookie store is exactly what the reference tools do (they
/// reach the same store through Selenium/CDP, this reaches it through
/// CookieManager).
bool isGrowtopiaHost(const std::wstring& url) {
    return url.find(L"growtopiagame.com") != std::wstring::npos ||
           url.find(L"growtopia1.com") != std::wstring::npos;
}

std::wstring widen(const std::string& s) {
    if (s.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), size);
    return out;
}

/// Window messages the worker posts to itself to marshal work onto the UI thread
/// WebView2 requires.
constexpr UINT kRunOnUiThread = WM_APP + 1;
/// Timer id for the click on the email step's "Next" button. Google requires a
/// click to advance; pressing Enter alone does not always submit its form.
constexpr UINT_PTR kNextTimer = 2;
/// Timer id for re-reading the page while the pane is open.
constexpr UINT_PTR kScrapeTimer = 3;
/// How often the page is re-read. 400 ms makes the pane close within half a
/// second of the token appearing; polling faster than that buys nothing a human
/// can see.
constexpr UINT kScrapeIntervalMs = 400;

/// Returns the visible text of the page and of every same-origin frame, joined.
///
/// The ltoken reply is a JSON document, but the token is not always in the
/// top-level one: the web login posts its `validate` form from inside the page,
/// and a reply can land in a frame while the outer document stays the form. A
/// search of `document.body` alone then finds nothing while the user is looking
/// straight at the token, so the frames are read too.
constexpr wchar_t kPageTextProbe[] =
    L"(function(){"
    L"var parts=[];"
    L"function push(d){try{if(!d||!d.body){return;}"
    L"var t=d.body.innerText||d.body.textContent;"
    L"if(t){parts.push(t);}}catch(e){}}"
    L"push(document);"
    L"var f=document.querySelectorAll('iframe');"
    L"for(var i=0;i<f.length;i++){try{push(f[i].contentDocument);}catch(e){}}"
    L"return parts.join('\\n');})()";

} // namespace

/// The whole browser lives behind this. It is a Win32 top-level window (not a
/// GLFW one: GLFW owns its own loop and this needs a message pump of its own),
/// its client area is entirely covered by the WebView2 controller.
struct GoogleSignIn::Impl {
    std::thread worker;
    std::atomic<bool> running{false};
    std::atomic<bool> cancelRequested{false};

    mutable std::mutex resultMutex;
    GoogleSignInResult result;

    // Everything below runs on `worker`.
    HWND hwnd = nullptr;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> webview;
    std::string startUrl;
    /// Held only for the sign-in, never logged. Emptied when it finishes.
    std::string email;
    std::string password;
    /// Submitted to the account-creation form when the Google account has no
    /// Growtopia account. Empty means the user types it in the pane.
    std::string newAccountName;
    /// Guards the creation form against a submit loop: the page comes back with
    /// the form still on it when the name is refused, and resubmitting the same
    /// refused name would spin. One attempt, then the user is in charge.
    bool nameSubmitted = false;

    void setResult(GoogleSignInState state, std::string ltoken, std::string detail) {
        std::lock_guard lock(resultMutex);
        result.state = state;
        result.ltoken = std::move(ltoken);
        result.detail = std::move(detail);
    }

    /// Reads every cookie and returns the ltoken, if one of the Growtopia cookies
    /// holds it. WebView2's cookie API is asynchronous: GetCookies delivers the
    /// list through a completion handler, which runs on the same message loop the
    /// pane pumps, so writing the result and closing the window from inside it is
    /// safe.
    void harvestToken(ComPtr<ICoreWebView2CookieManager> cookies) {
        const HRESULT postResult = cookies->GetCookies(
            L"https://www.growtopiagame.com",
            Callback<ICoreWebView2GetCookiesCompletedHandler>(
                [this](HRESULT result, ICoreWebView2CookieList* list) -> HRESULT {
                    if (FAILED(result) || list == nullptr) {
                        return S_OK;
                    }
                    UINT count = 0;
                    list->get_Count(&count);
                    std::string token;
                    for (UINT i = 0; i < count; ++i) {
                        ComPtr<ICoreWebView2Cookie> cookie;
                        if (FAILED(list->GetValueAtIndex(i, &cookie)) || cookie == nullptr) {
                            continue;
                        }
                        LPWSTR name = nullptr;
                        LPWSTR value = nullptr;
                        cookie->get_Name(&name);
                        cookie->get_Value(&value);
                        const std::string nameA =
                            name != nullptr ? std::string(name, name + wcslen(name)) : std::string();
                        const std::string valueA =
                            value != nullptr ? std::string(value, value + wcslen(value)) : std::string();
                        // The ltoken cookie is named "ltoken" by the login
                        // endpoints. Match on the name, not on position.
                        if (nameA == "ltoken" && !valueA.empty()) {
                            token = valueA;
                        }
                        if (name != nullptr) {
                            CoTaskMemFree(name);
                        }
                        if (value != nullptr) {
                            CoTaskMemFree(value);
                        }
                    }
                    if (!token.empty()) {
                        setResult(GoogleSignInState::Success, std::move(token), {});
                        PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    }
                    return S_OK;
                })
                .Get());
        if (FAILED(postResult)) {
            // Most calls happen before sign-in, when there is no session yet; a
            // refusal here is normal and not worth reporting.
        }
    }

    void onNavigationCompleted(ICoreWebView2* sender) {
        LPWSTR src = nullptr;
        sender->get_Source(&src);
        if (src == nullptr) {
            return;
        }
        const std::wstring url(src);
        CoTaskMemFree(src);

        if (url.find(L"accounts.google.com") != std::wstring::npos) {
            // Google's two-step form. The email page and the password page are the
            // same host but different pages, and the password must be typed only
            // once the password page has actually finished loading -- typing it on
            // a timer raced the page load and typed into nothing.
            onGooglePage(sender, url);
            return;
        }
        if (!isGrowtopiaHost(url)) {
            return;
        }
        // Account creation. An email with no Growtopia account behind it lands on
        // this form instead of on the JSON token reply, and the form itself
        // carries no token -- the token is the POST it makes. `/validate/` is
        // that POST's own answer, which does carry one, so it must fall through
        // to the scrape below.
        const bool creationForm = url.find(L"/player/growid/logon-name/") != std::wstring::npos &&
                                  url.find(L"/logon-name/validate/") == std::wstring::npos;
        if (creationForm) {
            if (!newAccountName.empty() && !nameSubmitted) {
                nameSubmitted = true;
                submitLogonName(sender);
            }
            return;
        }
        // Growtopia answered. The web login returns a JSON body whose `token`
        // field *is* the ltoken (the reference tools read the same field); a
        // cookie of that name is not what carries it, so the body is read first
        // and the cookie store is only a fallback.
        scrapeTokenFromPage(sender);
    }

    /// Fills Growtopia's "Choose your name in Growtopia" form and submits it.
    ///
    /// One script sets the field and posts it in the same call, because a value
    /// set in one round trip and a submit in the next can half-happen if the
    /// page redraws in between. `form.submit()` deliberately bypasses the page's
    /// own submit handler, whose only job is to disable the button against a
    /// double click -- going through it would leave that guard able to swallow
    /// the one submit this makes.
    void submitLogonName(ICoreWebView2* sender) {
        ComPtr<ICoreWebView2_2> webview2;
        if (FAILED(sender->QueryInterface(IID_PPV_ARGS(&webview2))) || webview2 == nullptr) {
            return;
        }
        const std::wstring script =
            L"(function(){"
            L"var f=document.getElementById('loginForm');"
            L"var e=document.getElementById('login-name')||document.querySelector('input[name=logonName]');"
            L"if(!f||!e){return 'noform';}"
            // escapeJson escapes the quote and the backslash, so the name cannot
            // close this string literal and change the script.
            L"e.value=\"" + escapeJson(widen(newAccountName)) + L"\";"
            L"f.submit();"
            L"return 'submitted';"
            L"})()";
        webview2->ExecuteScript(script.c_str(), nullptr);
    }

    /// Decides which Google page loaded and fills it, or clicks Next. Called on
    /// every navigation within accounts.google.com.
    void onGooglePage(ICoreWebView2* sender, const std::wstring& url) {
        ComPtr<ICoreWebView2_2> webview2;
        if (FAILED(sender->QueryInterface(IID_PPV_ARGS(&webview2))) || webview2 == nullptr) {
            return;
        }
        // The challenge/password URL contains "/challenge/pwd". Only then is the
        // password field present and ready -- this replaces the old blind timer.
        const bool passwordPage = url.find(L"/challenge/pwd") != std::wstring::npos ||
                                  url.find(L"challenge/pwd") != std::wstring::npos;
        if (passwordPage) {
            typePassword();
            return;
        }
        // Otherwise it is either the identifier (email) page or the account
        // chooser. The chooser has no email field, so tryAutoFill had nothing to
        // fill and the pane sat there until the user closed it.
        chooseAccountOrAddNew(sender);
    }

    /// Handles Google's account chooser.
    ///
    /// Once a Google session exists, `prompt=select_account` sends the flow here
    /// instead of to the email form. The click is the one the user would make: the
    /// account they typed, when it is listed, and otherwise the last row --
    /// "Use another account" -- which is where a different email is entered. The
    /// page has no email field to look for, so the check is the account rows
    /// themselves; when there are none this is the normal email page and
    /// tryAutoFill takes over.
    void chooseAccountOrAddNew(ICoreWebView2* sender) {
        if (email.empty()) {
            return;  // a manual sign-in: which account is the user's to pick
        }
        ComPtr<ICoreWebView2_2> webview2;
        if (FAILED(sender->QueryInterface(IID_PPV_ARGS(&webview2))) || webview2 == nullptr) {
            return;
        }
        std::wstring wanted = widen(email);
        // Google stores the address in lowercase here, and the match is exact:
        // a partial match would pick the wrong account.
        for (wchar_t& ch : wanted) {
            ch = static_cast<wchar_t>(towlower(ch));
        }
        const std::wstring script =
            L"(function(){"
            L"var rows=document.querySelectorAll('[data-identifier]');"
            L"if(!rows||rows.length===0){return 'identifier';}"
            L"var want='" + escapeJson(wanted) + L"';"
            L"for(var i=0;i<rows.length;i++){"
            L"var id=(rows[i].getAttribute('data-identifier')||'').toLowerCase();"
            L"if(want&&id===want){rows[i].click();return 'picked';}}"
            // No exact match: take the last link that is not an account, which is
            // the chooser's "Use another account" row. Located structurally rather
            // than by its text, which is translated.
            L"var links=document.querySelectorAll('div[role=\"link\"]');"
            L"var addNew=null;"
            L"for(var j=0;j<links.length;j++){"
            L"if(!links[j].hasAttribute('data-identifier')){addNew=links[j];}}"
            L"if(addNew){addNew.click();return 'another';}"
            L"return 'stuck';"
            L"})()";
        webview2->ExecuteScript(
            script.c_str(),
            Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                [this, webview2](HRESULT result, LPCWSTR value) -> HRESULT {
                    if (FAILED(result) || value == nullptr) {
                        return S_OK;
                    }
                    const std::wstring answer(value);
                    if (answer.find(L"identifier") != std::wstring::npos) {
                        tryAutoFill(webview2.Get());
                    }
                    return S_OK;
                })
                .Get());
    }

    /// The scrape timer's half of `scrapeTokenFromPage`: re-read the open page.
    void pollForToken() { scrapeTokenFromPage(webview.Get()); }

    /// Reads the ltoken out of the page. The Growtopia login reply is a JSON
    /// document, so the token is in its text; executing a script that returns the
    /// body lets us parse it without a navigation hook. A cookie fallback covers
    /// the case where a different endpoint sets the session as a cookie instead.
    ///
    /// Called both on `NavigationCompleted` and from a timer: the event alone is
    /// not a reliable trigger, because a reply can land in a frame and a body
    /// written by script is not in the document yet when the event fires. Reading
    /// what is on screen is the definition of "the user can see the token", so it
    /// is what this searches. The call is idempotent and cheap.
    void scrapeTokenFromPage(ICoreWebView2* sender) {
        if (sender == nullptr) {
            return;
        }
        {
            std::lock_guard lock(resultMutex);
            if (result.state == GoogleSignInState::Success) {
                return;
            }
        }
        ComPtr<ICoreWebView2_2> webview2;
        if (FAILED(sender->QueryInterface(IID_PPV_ARGS(&webview2))) || webview2 == nullptr) {
            return;
        }
        webview2->ExecuteScript(
            kPageTextProbe,
            Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                [this](HRESULT result, LPCWSTR json) -> HRESULT {
                    if (FAILED(result) || json == nullptr) {
                        return S_OK;
                    }
                    // ExecuteScript returns the value JSON-encoded, so the page
                    // text arrives as a quoted JSON string with escapes. Decode
                    // just enough to find "token":"...".
                    const std::wstring raw(json);
                    const std::string body = decodeScriptResult(raw);
                    const std::string token = extractJsonToken(body);
                    if (!token.empty()) {
                        setResult(GoogleSignInState::Success, token, {});
                        PostMessageW(hwnd, WM_CLOSE, 0, 0);
                        return S_OK;
                    }
                    // No token in the body: this endpoint may have set the session
                    // as a cookie instead, so fall back to the cookie store.
                    if (webview != nullptr) {
                        ComPtr<ICoreWebView2_2> page;
                        if (SUCCEEDED(webview->QueryInterface(IID_PPV_ARGS(&page))) &&
                            page != nullptr) {
                            ComPtr<ICoreWebView2CookieManager> cookies;
                            if (SUCCEEDED(page->get_CookieManager(&cookies)) && cookies != nullptr) {
                                harvestToken(cookies);
                            }
                        }
                    }
                    return S_OK;
                })
                .Get());
    }

    /// Extract the "token" value from a Growtopia login JSON body. Handles the
    /// base64 token, which contains '/' and '+' and no unescaped quote, so a scan
    /// between the key and the next quote is exact.
    static std::string extractJsonToken(const std::string& body) {
        const std::string key = "\"token\"";
        const size_t at = body.find(key);
        if (at == std::string::npos) {
            return {};
        }
        const size_t colon = body.find(':', at + key.size());
        if (colon == std::string::npos) {
            return {};
        }
        const size_t openQuote = body.find('"', colon + 1);
        if (openQuote == std::string::npos) {
            return {};
        }
        const size_t closeQuote = body.find('"', openQuote + 1);
        if (closeQuote == std::string::npos) {
            return {};
        }
        std::string token = body.substr(openQuote + 1, closeQuote - openQuote - 1);
        // The JSON escapes '/' as "\/"; undo that and the common escapes so the
        // token goes on the wire as the server minted it.
        std::string out;
        out.reserve(token.size());
        for (size_t i = 0; i < token.size(); ++i) {
            if (token[i] == '\\' && i + 1 < token.size()) {
                out.push_back(token[i + 1]);
                ++i;
            } else {
                out.push_back(token[i]);
            }
        }
        return out;
    }

    /// ExecuteScript hands back a JSON-encoded result; when the script returns a
    /// string, the value is itself a quoted, escaped JSON string. This returns the
    /// string with the outer quotes and escapes removed.
    static std::string decodeScriptResult(const std::wstring& raw) {
        std::string narrow(raw.begin(), raw.end());
        if (narrow.size() >= 2 && narrow.front() == '"' && narrow.back() == '"') {
            narrow = narrow.substr(1, narrow.size() - 2);
        }
        std::string out;
        out.reserve(narrow.size());
        for (size_t i = 0; i < narrow.size(); ++i) {
            if (narrow[i] == '\\' && i + 1 < narrow.size()) {
                const char next = narrow[i + 1];
                switch (next) {
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(next); break;
                }
                ++i;
            } else {
                out.push_back(narrow[i]);
            }
        }
        return out;
    }

    /// Types the stored email and password into the Google form, one step at a
    /// time.
    ///
    /// This uses CDP input events (`Input.insertText`) rather than assigning
    /// `element.value`. Assigning a value is what Google's bot detection is built
    /// to catch: it sees a filled field with no keystrokes and refuses with "this
    /// browser or app may not be secure". CDP input goes through the same path a
    /// real keyboard does.
    ///
    /// It is deliberately best-effort and adds no failure state: Google's form
    /// markup changes, its challenge is not something this defeats, and a user
    /// who has to type the last field by hand is a far better outcome than a
    /// hard failure. A short timer between steps keeps the form from being filled
    /// in one paint frame, which is itself a bot signal.
    void tryAutoFill(ICoreWebView2* sender) {
        if (email.empty()) {
            return;
        }
        ComPtr<ICoreWebView2_2> webview2;
        if (FAILED(sender->QueryInterface(IID_PPV_ARGS(&webview2))) || webview2 == nullptr) {
            return;
        }
        // Find the first visible email field and click it, so CDP's insertText has
        // somewhere to land. The selector is Google's own input type, which has
        // been stable far longer than its class names.
        const std::wstring focusEmail = L"(function(){"
                                        L"var e=document.querySelector('input[type=\"email\"]');"
                                        L"if(e){e.focus();}"
                                        L"})()";
        webview2->ExecuteScript(focusEmail.c_str(), nullptr);
        webview2->CallDevToolsProtocolMethod(
            L"Input.insertText", (L"{\"text\":\"" + escapeJson(widen(email)) + L"\"}").c_str(),
            nullptr);
        // Click "Next" to advance to the password page. The password is typed by
        // onGooglePage when that page has actually loaded -- a timer here raced
        // the load and typed into nothing.
        SetTimer(hwnd, kNextTimer, 700, nullptr);
    }

    /// Clicks the "Next" button on the current Google page. Tries the known ids
    /// first and falls back to any submit button, because Google renames ids
    /// between its own redesigns and a bare Enter is unreliable.
    void clickNext() {
        if (webview == nullptr) {
            return;
        }
        ComPtr<ICoreWebView2_2> webview2;
        if (FAILED(webview->QueryInterface(IID_PPV_ARGS(&webview2))) || webview2 == nullptr) {
            return;
        }
        const std::wstring script =
            L"(function(){"
            L"var b=document.querySelector('#identifierNext button')"
            L"||document.querySelector('#passwordNext button')"
            L"||document.querySelector('button[type=submit]')"
            L"||document.querySelector('[role=button]');"
            L"if(b){b.click();return 'clicked';}return 'none';"
            L"})()";
        webview2->ExecuteScript(script.c_str(), nullptr);
    }

    /// The second half of auto-fill: focus the password field, type it, and press
    /// Enter. Runs from the timer message, so it lands after the email step had a
    /// moment to advance the form.
    void typePassword() {
        if (webview == nullptr || password.empty()) {
            return;
        }
        ComPtr<ICoreWebView2_2> webview2;
        if (FAILED(webview->QueryInterface(IID_PPV_ARGS(&webview2))) || webview2 == nullptr) {
            return;
        }
        const std::wstring focusPassword = L"(function(){"
                                           L"var e=document.querySelector('input[type=\"password\"]');"
                                           L"if(e){e.focus();}"
                                           L"})()";
        webview2->ExecuteScript(focusPassword.c_str(), nullptr);
        webview2->CallDevToolsProtocolMethod(
            L"Input.insertText", (L"{\"text\":\"" + escapeJson(widen(password)) + L"\"}").c_str(),
            nullptr);
        // Click the submit the same way as the email step, then fall back to a
        // keyed Enter so a page without a matching button still advances.
        const std::wstring submit =
            L"(function(){"
            L"var b=document.querySelector('#passwordNext button')"
            L"||document.querySelector('button[type=submit]')"
            L"||document.querySelector('[role=button]');"
            L"if(b){b.click();return 'clicked';}return 'none';"
            L"})()";
        webview2->ExecuteScript(submit.c_str(), nullptr);
        webview2->CallDevToolsProtocolMethod(
            L"Input.dispatchKeyEvent",
            L"{\"type\":\"keyDown\",\"windowsVirtualKeyCode\":13,\"key\":\"Enter\"}", nullptr);
        webview2->CallDevToolsProtocolMethod(
            L"Input.dispatchKeyEvent",
            L"{\"type\":\"keyUp\",\"windowsVirtualKeyCode\":13,\"key\":\"Enter\"}", nullptr);
    }

    /// Minimal JSON string escaping for the CDP payloads above.
    static std::wstring escapeJson(const std::wstring& value) {
        std::wstring out;
        out.reserve(value.size());
        for (wchar_t c : value) {
            switch (c) {
            case L'"':
                out += L"\\\"";
                break;
            case L'\\':
                out += L"\\\\";
                break;
            case L'\n':
                out += L"\\n";
                break;
            case L'\r':
                out += L"\\r";
                break;
            case L'\t':
                out += L"\\t";
                break;
            default:
                out += c;
                break;
            }
        }
        return out;
    }

    void createWebView() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

        ComPtr<ICoreWebView2EnvironmentOptions> options =
            Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
        if (options != nullptr) {
            // A normal-looking desktop browser. The reference tools randomise the
            // UA; this uses a stable Chrome-like one, which is enough for a
            // sign-in a human performs.
            options->put_AdditionalBrowserArguments(L"--disable-features=msWebOOUI,msPdfOOUI");
        }

        const std::wstring userData = [] {
            wchar_t buffer[MAX_PATH] = {};
            GetTempPathW(MAX_PATH, buffer);
            return std::wstring(buffer) + L"sylphie_webview2";
        }();
        const std::wstring userDataDir = userData;

        HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
            nullptr, userDataDir.c_str(), options.Get(),
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [this](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
                    if (FAILED(result) || env == nullptr) {
                        std::string detail = "WebView2 runtime could not be started (hr=0x";
                        char hex[16] = {};
                        std::snprintf(hex, sizeof(hex), "%08lX", static_cast<unsigned long>(result));
                        detail += hex;
                        detail += ")";
                        setResult(GoogleSignInState::Failed, {}, std::move(detail));
                        PostMessageW(hwnd, WM_CLOSE, 0, 0);
                        return S_OK;
                    }
                    return env->CreateCoreWebView2Controller(
                        hwnd,
                        Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                            [this](HRESULT cresult, ICoreWebView2Controller* ctrl) -> HRESULT {
                                if (FAILED(cresult) || ctrl == nullptr) {
                                    setResult(GoogleSignInState::Failed, {},
                                               "the browser controller could not be created");
                                    PostMessageW(hwnd, WM_CLOSE, 0, 0);
                                    return S_OK;
                                }
                                controller = ctrl;
                                controller->get_CoreWebView2(&webview);
                                resize();

                                ComPtr<ICoreWebView2Settings> settings;
                                if (SUCCEEDED(webview->get_Settings(&settings)) && settings != nullptr) {
                                    settings->put_IsStatusBarEnabled(FALSE);
                                    settings->put_AreDefaultContextMenusEnabled(FALSE);
                                }
                                EventRegistrationToken token{};
                                webview->add_NavigationCompleted(
                                    Callback<ICoreWebView2NavigationCompletedEventHandler>(
                                        [this](ICoreWebView2* sender,
                                               ICoreWebView2NavigationCompletedEventArgs*) -> HRESULT {
                                            onNavigationCompleted(sender);
                                            return S_OK;
                                        })
                                        .Get(),
                                    &token);
                                // The navigation event is not a reliable trigger on
                                // its own (a reply can land in a frame, and a body
                                // written by script is not in the document yet when
                                // it fires), so the page is also read on a timer.
                                SetTimer(hwnd, kScrapeTimer, kScrapeIntervalMs, nullptr);
                                callPeerIdentity();
                                webview->Navigate(widen(startUrl).c_str());
                                return S_OK;
                            })
                            .Get());
                })
                .Get());

        if (FAILED(hr)) {
            setResult(GoogleSignInState::Failed, {},
                       "the WebView2 runtime is not available on this machine");
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
    }

    /// Post an empty cookie note so the flow works even on a build where the
    /// cookie API needs the controller to have finished navigating once.
    void callPeerIdentity() {}

    void resize() {
        if (controller == nullptr || hwnd == nullptr) {
            return;
        }
        RECT bounds = {};
        GetClientRect(hwnd, &bounds);
        controller->put_Bounds(bounds);
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
        Impl* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg) {
        case WM_TIMER:
            if (self != nullptr) {
                if (wparam == kNextTimer) {
                    KillTimer(hwnd, kNextTimer);
                    self->clickNext();
                } else if (wparam == kScrapeTimer) {
                    self->pollForToken();
                }
            }
            return 0;
        case WM_SIZE:
            if (self != nullptr) {
                self->resize();
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wparam, lparam);
        }
    }

    void run() {
        running.store(true);
        setResult(GoogleSignInState::Running, {}, {});

        // The Runtime is a separate product install: part of Windows 11, nearly
        // always on Windows 10, and absent from a clean Windows Server 2016/2019
        // -- the machine a user rents as a VPS. It is made available before the
        // pane exists, so the user is never shown an empty browser window that
        // can only fail, and so the failure carries a way forward instead of the
        // bare "runtime is not available" this used to report.
        const WebView2BootstrapResult runtime = ensureWebView2Runtime();
        if (!runtime.available) {
            setResult(GoogleSignInState::Failed, {}, runtime.detail);
            running.store(false);
            return;
        }

        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &Impl::WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"SylphieGoogleSignIn";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassExW(&wc);

        hwnd = CreateWindowExW(0, wc.lpszClassName, L"Sign in with Google",
                               WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 560, 720, nullptr,
                               nullptr, wc.hInstance, nullptr);
        if (hwnd == nullptr) {
            setResult(GoogleSignInState::Failed, {}, "the sign-in window could not be created");
            running.store(false);
            return;
        }
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);

        createWebView();

        MSG message = {};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }

        controller = nullptr;
        webview = nullptr;
        // The password lived only as long as the browser did. Overwrite it so it
        // does not sit in freed memory for the rest of the process.
        if (!password.empty()) {
            SecureZeroMemory(password.data(), password.size());
        }
        password.clear();
        email.clear();
        {
            std::lock_guard lock(resultMutex);
            if (result.state == GoogleSignInState::Running) {
                result.state = GoogleSignInState::Failed;
                result.detail = "the window was closed before a token was captured";
                result.cancelled = true;
            }
        }
        running.store(false);
    }
};

GoogleSignIn::GoogleSignIn() : impl_(std::make_unique<Impl>()) {}

GoogleSignIn::~GoogleSignIn() {
    cancel();
    if (impl_ != nullptr && impl_->worker.joinable()) {
        impl_->worker.join();
    }
}

bool GoogleSignIn::start(std::string startUrl, std::string email, std::string password,
                         std::string newAccountName) {
    if (impl_ == nullptr || impl_->running.load()) {
        return false;
    }
    if (startUrl.empty()) {
        impl_->setResult(GoogleSignInState::Failed, {},
                         "no sign-in URL was available from the dashboard");
        return false;
    }
    if (impl_->worker.joinable()) {
        impl_->worker.join();
    }
    impl_->cancelRequested.store(false);
    impl_->startUrl = std::move(startUrl);
    impl_->email = std::move(email);
    impl_->password = std::move(password);
    impl_->newAccountName = std::move(newAccountName);
    impl_->nameSubmitted = false;
    impl_->worker = std::thread([impl = impl_.get()] { impl->run(); });
    return true;
}

GoogleSignInResult GoogleSignIn::result() const {
    if (impl_ == nullptr) {
        return {};
    }
    std::lock_guard lock(impl_->resultMutex);
    return impl_->result;
}

void GoogleSignIn::cancel() {
    if (impl_ == nullptr) {
        return;
    }
    impl_->cancelRequested.store(true);
    if (impl_->hwnd != nullptr) {
        PostMessageW(impl_->hwnd, WM_CLOSE, 0, 0);
    }
}

} // namespace sylphie::ui

#else // no WebView2

namespace sylphie::ui {

struct GoogleSignIn::Impl {
    std::mutex resultMutex;
    GoogleSignInResult result;
};

GoogleSignIn::GoogleSignIn() : impl_(std::make_unique<Impl>()) {}
GoogleSignIn::~GoogleSignIn() = default;

bool GoogleSignIn::start(std::string, std::string, std::string, std::string) {
    std::lock_guard lock(impl_->resultMutex);
    impl_->result.state = GoogleSignInState::Failed;
    impl_->result.detail = "this build has no WebView2 support";
    return false;
}

GoogleSignInResult GoogleSignIn::result() const {
    std::lock_guard lock(impl_->resultMutex);
    return impl_->result;
}

void GoogleSignIn::cancel() {}

} // namespace sylphie::ui

#endif
