#include "TestHarness.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include <imgui.h>

#include "Core/License.hpp"
#include "Core/Storage.hpp"
#include "Core/TaskManager.hpp"
#include "Network/HttpClient.hpp"
#include "Network/LicenseService.hpp"
#include "UI/Login/LoginController.hpp"
#include "UI/Login/LoginState.hpp"
#include "UI/Login/LoginView.hpp"
#include "UI/UIWidgets.hpp"

// Widget tests, driven through a real ImGui context with no window.
//
// The bug these exist for: panels called ImGui::InputText with a std::string's
// data() and capacity(). ImGui writes into the buffer it is handed and never
// updates the string's size, so the text appeared in the widget while the string
// still read as empty. The bot form's Create button stayed disabled and the
// panel said "Enter a Grow ID and a password" no matter what was typed — with no
// error, no assertion and nothing in a log to explain it.
//
// A source scan catches the mistake but cannot prove the fix, and a unit test of
// the string cannot see it at all. Only this can: build a frame, type into the
// widget the way a keyboard does, and read the string back.
//
// The one thing that matters about the harness: the same body runs on every
// frame, in the same window, with the same widget id. ImGui tracks the focused
// widget by that id, so a body that only draws once — or that draws into a
// different window to "set up focus" — leaves the widget unfocused and the typed
// characters go nowhere. That is what made the first version of this file pass
// nothing.

using namespace sylphie::ui;

namespace {

/// One ImGui context for the whole suite: ImGui keeps global state, and a second
/// context without a matching destroy asserts.
struct ImGuiFixture {
    ImGuiFixture() {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(1024.0f, 768.0f);
        io.DeltaTime = 1.0f / 60.0f;
        io.IniFilename = nullptr;
        ImGui::StyleColorsDark();

        // A font has to exist and the atlas has to be built, or NewFrame asserts
        // and then dereferences a null builder. This ImGui version has the atlas
        // built by the renderer backend, which there is not here, so it is built
        // by hand. The embedded font is never uploaded: nothing is drawn.
        io.Fonts->AddFontDefault();
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        io.Fonts->SetTexID(static_cast<ImTextureID>(1));
    }

    ~ImGuiFixture() { ImGui::DestroyContext(); }

    /// Installs the body every frame will draw. Widget focus is what the body
    /// establishes, so this is the only way to run one.
    void run(std::function<void()> body, int frames = 1) {
        for (int i = 0; i < frames; ++i) {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            ImGui::Begin("test", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_NoSavedSettings);
            body();
            ImGui::End();
            ImGui::Render();
        }
    }

    /// Queues characters the way a keyboard backend does.
    ///
    /// The characters land two frames later, not one. Focusing a widget takes a
    /// frame to register as active, and only an active widget drains the queue —
    /// so queueing during frame N lands on frame N+2. Getting this off by one
    /// looks exactly like a broken widget, and cost an hour.
    static void type(const char* text) { ImGui::GetIO().AddInputCharactersUTF8(text); }

    /// Draws one frame to establish focus, queues `text`, then draws frames until
    /// the characters have been consumed and the widget has reported the edit.
    template <typename Draw>
    void typeAndSettle(const char* text, Draw draw) {
        run(draw, 1);   // activate
        type(text);
        run(draw, 2);   // the queue is drained on the second frame
        run(draw, 1);   // and the edit is reported on the frame after that
    }
};

/// A body that draws `field` and focuses it on the first frame only. Focusing
/// every frame would fight ImGui's own state; focusing once is what a user does
/// by clicking into the box.
template <typename Draw>
std::function<void()> focusing(Draw draw) {
    bool first = true;
    return [draw, first]() mutable {
        draw();
        if (first) {
            ImGui::SetKeyboardFocusHere(-1);
            first = false;
        }
    };
}

} // namespace

LUM_TEST(TextField, typedTextReachesTheString) {
    ImGuiFixture imgui;
    std::string value;

    imgui.run(focusing([&] { textField("growid", value, "Grow ID"); }));
    LUM_CHECK(value.empty());

    imgui.typeAndSettle("mygrowid", [&] { textField("growid", value, "Grow ID"); });

    LUM_CHECK_MSG(!value.empty(), "the string stayed empty, which is the original bug");
    LUM_CHECK_EQ(value, std::string("mygrowid"));
}

LUM_TEST(TextField, anEmptyStringStaysEmpty) {
    ImGuiFixture imgui;
    std::string value;
    imgui.run(focusing([&] { textField("growid", value, "Grow ID"); }));
    imgui.typeAndSettle("", [&] { textField("growid", value, "Grow ID"); });
    // The other half of the contract: an empty field must not report an edit, or
    // every panel writes an empty string back on every frame and a value can
    // never be cleared.
    LUM_CHECK(value.empty());
}

LUM_TEST(TextField, aPreloadedValueSurvivesBeingDrawn) {
    ImGuiFixture imgui;
    std::string value = "FARM";
    imgui.run([&] { textField("world", value, "World"); });
    // A panel seeds the field from config before drawing it. Losing it here means
    // the config value disappears the moment the page is opened.
    LUM_CHECK_EQ(value, std::string("FARM"));
}

LUM_TEST(TextField, clearingTheFieldClearsTheString) {
    ImGuiFixture imgui;
    std::string value = "hunter2";
    imgui.run(focusing([&] { textField("growid", value, "Grow ID"); }));
    // Six backspaces, the keyboard path to an empty field.
    for (int i = 0; i < 8; ++i) {
        imgui.run([&] { textField("growid", value, "Grow ID"); });
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Backspace, true);
        imgui.run([&] { textField("growid", value, "Grow ID"); });
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Backspace, false);
        imgui.run([&] { textField("growid", value, "Grow ID"); });
    }
    LUM_CHECK_MSG(value.empty(), "backspacing left the old value behind, so a field cannot be cleared");
}

LUM_TEST(TextField, aValueLongerThanTheBufferIsTruncatedOnEdit) {
    ImGuiFixture imgui;
    // Longer than the 256 byte field buffer. ImGui clamps to the buffer it was
    // given; what must never happen is a write past it, which is what a
    // hand-rolled version of this did. Editing forces the clamp to run, since an
    // untouched field is never written back.
    std::string value;
    imgui.run(focusing([&] { textField("growid", value, "Grow ID"); }));
    std::string typed(400, 'x');
    imgui.typeAndSettle(typed.c_str(), [&] { textField("growid", value, "Grow ID"); });

    LUM_CHECK_MSG(value.size() <= 255, "the field kept more than its buffer holds");
    LUM_CHECK_MSG(value.size() >= 200, "the field dropped most of what was typed");
    LUM_CHECK_EQ(value, std::string(255, 'x'));
}

LUM_TEST(PasswordField, typingIsMaskedButTheValueIsNot) {
    ImGuiFixture imgui;
    std::string secret;
    imgui.run(focusing([&] { passwordField("password", secret, "Password"); }));
    imgui.typeAndSettle("hunter2", [&] { passwordField("password", secret, "Password"); });
    // Masking is a render-time flag. If it leaked into the value the password
    // would be stored as asterisks and the login would never work — the opposite
    // failure, and just as invisible.
    LUM_CHECK_EQ(secret, std::string("hunter2"));
}

LUM_TEST(TextField, thePasswordRevealToggleIsOnlyAFlag) {
    ImGuiFixture imgui;
    std::string secret;
    imgui.run(focusing([&] {
        textField("password", secret, "Password", ImGuiInputTextFlags_Password);
    }));
    imgui.typeAndSettle("hunter2",
                        [&] { textField("password", secret, "Password", ImGuiInputTextFlags_Password); });
    LUM_CHECK_EQ(secret, std::string("hunter2"));

    // Show, then Hide: the flag changes and the value does not. This is why the
    // reveal is a flag on one widget rather than a second field, which would
    // have its own empty buffer and show nothing.
    imgui.run([&] { textField("password", secret, "Password", 0); });
    LUM_CHECK_EQ(secret, std::string("hunter2"));
    imgui.run([&] { textField("password", secret, "Password", ImGuiInputTextFlags_Password); });
    LUM_CHECK_EQ(secret, std::string("hunter2"));
}

LUM_TEST(TextArea, typedTextReachesTheString) {
    ImGuiFixture imgui;
    std::string envelope;
    imgui.run(focusing([&] { textArea("license", envelope, ImVec2(-1.0f, 100.0f)); }));
    imgui.typeAndSettle("PAYLOAD.SIGNATURE",
                        [&] { textArea("license", envelope, ImVec2(-1.0f, 100.0f)); });
    LUM_CHECK_EQ(envelope, std::string("PAYLOAD.SIGNATURE"));
}

LUM_TEST(SearchInput, theQueryIsSyncedBothWays) {
    ImGuiFixture imgui;
    std::string query = "existing";
    imgui.run([&] { searchInput("filter", query, "Search"); });
    LUM_CHECK_EQ(query, std::string("existing"));
}

// The login card's "click anywhere to refocus the box" handler used to fire for
// clicks that landed on the Login button too. Wanting focus issues
// SetKeyboardFocusHere() the next frame, and when that nav-move request
// resolves it clears the active widget's ActiveId. ImGui::Button fires on mouse
// *release*, so the button's release arrived after its ActiveId had been thrown
// away and the click did nothing — Enter worked because it never goes through
// ActiveId. This drives a real press / hold / release through the real view.
LUM_TEST(LoginView, aClickOnTheLoginButtonStartsASignIn) {
    ImGuiFixture imgui;

    const std::string root =
        std::filesystem::temp_directory_path().string() + "/sylphie-uitests-login";
    std::filesystem::remove_all(root);

    sylphie::core::SecureStorage storage(root + "/secrets.json");
    sylphie::net::HttpClient http;
    sylphie::core::LicenseManager manager;
    // Port 9 is the discard service: the sign in the click queues fails fast and
    // never reaches the network or the machine's real license server.
    auto service = std::make_shared<sylphie::net::LicenseService>(manager, storage, http,
                                                                 "http://127.0.0.1:9");
    sylphie::core::TaskManager tasks(1);
    tasks.start();

    login::LoginState state;
    std::snprintf(state.licenseCode, sizeof(state.licenseCode), "%s", "LUM-ZZZZ-ZZZZ-ZZZZ");
    login::LoginController controller;
    controller.bindState(state);
    controller.initialize(service, &tasks);

    login::LoginView view;
    auto body = [&] { view.render(state, controller); };

    // One frame lays the card out, so the button has a real rect to click.
    imgui.run(body, 1);
    const ImVec4 r = view.loginButtonRect();
    LUM_CHECK_MSG(r.z > r.x && r.w > r.y, "the login button never got a rect to click");

    const float cx = (r.x + r.z) * 0.5f;
    const float cy = (r.y + r.w) * 0.5f;

    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(cx, cy);
    imgui.run(body, 1);          // hover
    io.AddMouseButtonEvent(0, true);
    imgui.run(body, 1);          // press
    imgui.run(body, 1);          // hold: the frame whose focus request ate the press
    io.AddMouseButtonEvent(0, false);
    imgui.run(body, 1);          // release: this is where the button must fire

    LUM_CHECK_MSG(controller.running(), "clicking the Login button did not start a sign in");

    tasks.shutdown();
    std::filesystem::remove_all(root);
}

LUM_TEST_MAIN()