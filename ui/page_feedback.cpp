// page_feedback.cpp: Feedback page.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// PAGE: FEEDBACK
// ============================================================

static int  g_fb_kind = 0;
std::string g_fb_text;     // grows with what you type (InputTextMultiline resize callback)
static char g_fb_contact[96] = {};
static bool g_fb_log = true;
static bool g_fb_sent_shown = false;

static int FbTextResize(ImGuiInputTextCallbackData* d)
{
    if (d->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* str = (std::string*)d->UserData;
        str->resize((size_t)d->BufTextLen);
        d->Buf = str->data();
    }
    return 0;
}

void PageFeedback(ImVec2 o, float W)
{
    struct Kind { const char* key; const char* label; Icon icon; const char* hint; };
    static const Kind KINDS[] = {
        { "bug",    "Something's broken", I_Bug,     "What happened, and what did you expect instead? If you know how to make it happen again, say so." },
        { "idea",   "Idea",               I_Bulb,    "What should Optimizer do that it doesn't? The more concrete, the better." },
        { "change", "Change something",   I_Sliders, "What already exists but works the wrong way, or annoys you?" },
        { "praise", "Nice words",         I_Heart,   "What do you like? Which games did it help with?" },
        { "other",  "Something else",     I_Message, "Anything that doesn't fit the others: questions, ideas, whatever." },
    };
    const int NKINDS = IM_ARRAYSIZE(KINDS);
    g_fb_kind = std::clamp(g_fb_kind, 0, NKINDS - 1);

    PageHeader(o, "Feedback", "Tell me what to add, what to change, or what's broken. It goes straight to the developer.");
    if (*DISCORD_INVITE) {   // or talk about it with everyone else
        const float bw = BtnWidth("Join the Discord", I_Discord, nullptr, 12.5f);
        if (Btn("##discord", ImVec2(o.x + W - bw, o.y + 2 * S), 36 * S, "Join the Discord", B_Ghost, I_Discord, nullptr, bw, 12.5f))
            bridge::open_url(DISCORD_INVITE);
        Tip("Help, ideas and news with other players (opens in your browser)");
    }
    float y = o.y + 62 * S * D();
    const int state = bridge::feedback_state();

    if (!bridge::feedback_available()) {   // self-built copy: no webhook baked in
        ImVec2 a(o.x, y), b(o.x + W, y + 116 * S);
        Card(a, b);
        DrawIcon(I_Info, ImVec2(a.x + 30 * S, a.y + 34 * S), 16, P.text3);
        Txt(Semi(), 13, a + ImVec2(50 * S, 26 * S), P.text, "Feedback only works in the official build");
        Txt(Body(), 12, a + ImVec2(50 * S, 50 * S), P.text2,
            "This copy was compiled from source, so it has no way to reach the developer.");
        Txt(Body(), 12, a + ImVec2(50 * S, 72 * S), P.text3, "github.com/" OPT_GITHUB_REPO);
        ImGui::SetCursorScreenPos(ImVec2(o.x, b.y));
        ImGui::Dummy(ImVec2(1, 8 * S));
        return;
    }
    if ((bridge::config_int("offline", 0) > 0)) {   // Offline mode: nothing leaves this PC
        ImVec2 a(o.x, y), b(o.x + W, y + 122 * S);
        Card(a, b);
        DrawIcon(I_Info, ImVec2(a.x + 30 * S, a.y + 34 * S), 16, P.text3);
        Txt(Semi(), 13, a + ImVec2(50 * S, 26 * S), P.text, "Offline mode is on");
        Txt(Body(), 12, a + ImVec2(50 * S, 50 * S), P.text2, "Feedback needs the internet, and Optimizer isn't connecting to it right now.");
        const float bw = BtnWidth("Internet settings", I_None, nullptr, 12.5f);
        if (Btn("##offset", ImVec2(a.x + 50 * S, a.y + 74 * S), 32 * S, "Internet settings", B_Secondary, I_None, nullptr, bw, 12.5f)) {
            g_set_tab = 2; g_page = PG_Settings;
        }
        ImGui::SetCursorScreenPos(ImVec2(o.x, b.y));
        ImGui::Dummy(ImVec2(1, 8 * S));
        return;
    }
    // just sent: thank-you panel until they start another one
    if (state == 2 && g_fb_sent_shown) {
        // stacked top to bottom (the card is drawn behind once we know how tall it is),
        // so nothing overlaps at any text size
        const float cx = o.x + W * 0.5f;
        LateCard card(ImVec2(o.x, y), W);
        float cy = y + 30 * S;
        DrawIcon(I_Check, ImVec2(cx, cy + 13 * S), 26, P.accent);
        cy += 26 * S + 16 * S;
        CenterText(Semi(), 16, cx, cy, P.text, "Thanks, that's on its way");
        cy += TextSize(Semi(), 16, "Ag").y + 8 * S;
        cy += CenterWrap(Body(), 12.5f, "Every message is read. If you left a contact, you might hear back.",
            cx, cy, W - 80 * S, P.text2);
        cy += 18 * S;
        const float bw = BtnWidth("Send another", I_None, nullptr, 12.5f);
        if (Btn("##fbagain", ImVec2(cx - bw * 0.5f, cy), 34 * S, "Send another", B_Secondary, I_None, nullptr, bw, 12.5f)) {
            bridge::clear_feedback_state();
            g_fb_sent_shown = false;
            g_fb_text.clear();
        }
        cy += 34 * S + 28 * S;
        card.End(cy);
        ImGui::SetCursorScreenPos(ImVec2(o.x, cy));
        ImGui::Dummy(ImVec2(1, 8 * S));
        return;
    }
    if (state == 2) g_fb_sent_shown = true;

    // ---- what kind of feedback ----
    {
        Label(ImVec2(o.x, y), "WHAT IS IT");
        y += 20 * S;
        const float gap = 8 * S, cw = (W - gap * (NKINDS - 1)) / NKINDS, ch = 62 * S;
        for (int i = 0; i < NKINDS; ++i) {
            const ImVec2 a(o.x + i * (cw + gap), y), b(a.x + cw, a.y + ch);
            ImGui::PushID(i);
            bool hov;
            if (Hit("##k", a, b - a, &hov)) g_fb_kind = i;
            const bool on = g_fb_kind == i;
            const float ht = HoverT("##h", hov), ot = HoverT("##o", on, 16.f);
            ImGui::PopID();
            DL()->AddRectFilled(a, b, LerpCol(LerpCol(P.surf, P.surf2, ht * 0.7f), P.surf2, ot), Rad(12));
            DL()->AddRect(a, b, LerpCol(P.line_soft, P.accent, ot), Rad(12), 0, 1.f + 0.5f * ot);
            DrawIcon(KINDS[i].icon, ImVec2((a.x + b.x) * 0.5f, a.y + 22 * S), 17, LerpCol(P.text3, P.accent, ot));
            const ImVec2 ts = TextSize(Body(), 11.5f, KINDS[i].label);
            TxtClip(on ? Semi() : Body(), 11.5f, ImVec2((a.x + b.x) * 0.5f - std::min(ts.x, cw - 12 * S) * 0.5f, b.y - 22 * S),
                on ? P.text : P.text2, KINDS[i].label, cw - 12 * S);
        }
        y += ch + 18 * S * D();
    }

    // ---- the message ----
    {
        Label(ImVec2(o.x, y), "YOUR MESSAGE");
        const std::string count = std::to_string(g_fb_text.size()) + " / 1900";
        const ImVec2 cs = NumSize(Body(), 11, count.c_str());
        NumTxt(Body(), 11, ImVec2(o.x + W - cs.x, y), g_fb_text.size() > 1900 ? P.warn : P.text3, count.c_str());
        y += 20 * S;
        const float th = 150 * S;
        DL()->AddRectFilled(ImVec2(o.x, y), ImVec2(o.x + W, y + th), P.log_bg, Rad(12));
        DL()->AddRect(ImVec2(o.x, y), ImVec2(o.x + W, y + th), P.line, Rad(12), 0, 1.f);
        ImGui::SetCursorScreenPos(ImVec2(o.x + 1, y + 1));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14 * S, 12 * S));
        ImGui::PushFont(Body(), 12.5f);
        if (g_fb_text.capacity() < 64) g_fb_text.reserve(64);
        ImGui::InputTextMultiline("##fbtext", g_fb_text.data(), g_fb_text.capacity() + 1,
            ImVec2(W - 2, th - 2), ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_WordWrap, FbTextResize, &g_fb_text);   // wraps like a paragraph
        ImGui::PopFont();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        if (g_fb_text.empty())   // hint text, since multiline has none of its own
            TxtClip(Body(), 12.5f, ImVec2(o.x + 15 * S, y + 13 * S), P.text3, KINDS[g_fb_kind].hint, W - 30 * S);
        y += th + 16 * S * D();
    }

    // ---- contact + what gets sent ----
    {
        const float gap = 14 * S, cw = (W - gap) * 0.5f;
        {   // contact
            const ImVec2 a(o.x, y), b(a.x + cw, y + 130 * S);
            Card(a, b);
            Label(a + ImVec2(16 * S, 14 * S), "CONTACT  (OPTIONAL)");
            Txt(Body(), 11.5f, a + ImVec2(16 * S, 34 * S), P.text3, "Your email, if you'd like a reply");
            // the box is centered in the room between the caption and the bottom of the card
            const float box_h = 12.5f * FS() + 18 * S;
            const float cap_bot = a.y + 34 * S + TextSize(Body(), 11.5f, "Ag").y;
            ImGui::SetCursorScreenPos(ImVec2(a.x + 16 * S, cap_bot + ((b.y - cap_bot) - box_h) * 0.5f));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12 * S, 9 * S));
            ImGui::PushFont(Body(), 12.5f);
            ImGui::SetNextItemWidth(cw - 32 * S);
            ImGui::InputTextWithHint("##fbcontact", "you@example.com", g_fb_contact, sizeof(g_fb_contact));
            ImGui::PopFont();
            ImGui::PopStyleVar();
        }
        {   // what gets attached
            const ImVec2 a(o.x + cw + gap, y), b(a.x + cw, y + 130 * S);
            Card(a, b);
            Label(a + ImVec2(16 * S, 14 * S), "SENT ALONG WITH IT");
            const float rh = 30 * S;
            float ry = a.y + 32 * S;
            const float iw = cw - 32 * S;
            bool specs = bridge::config_bool("feedback.include_specs", true);
            ImVec2 e = Row(ImVec2(a.x + 16 * S, ry), iw, rh, "My PC specs", nullptr, true);
            if (Toggle("##fbspecs", ImVec2(e.x - 38 * S, e.y - 11 * S), &specs)) bridge::set_config_bool("feedback.include_specs", specs);
            ry += rh;
            e = Row(ImVec2(a.x + 16 * S, ry), iw, rh, "Last 25 log lines", nullptr, true);
            if (Toggle("##fblog", ImVec2(e.x - 38 * S, e.y - 11 * S), &g_fb_log)) {}
            ry += rh + 6 * S;
            DL()->AddLine(ImVec2(a.x + 16 * S, ry), ImVec2(b.x - 16 * S, ry), P.line_soft, 1.f);
            Txt(Body(), 10.5f, ImVec2(a.x + 16 * S, ry + 10 * S), P.text3, "Always sent: version, current game and preset");
        }
        y += 130 * S + 16 * S * D();
    }

    // ---- send ----
    {
        const std::string msg = Trimmed(g_fb_text.c_str());
        const bool ok = msg.size() >= 4 && state != 1;
        const float bw = BtnWidth(state == 1 ? "Sending..." : "Send", I_Send, nullptr);
        if (Btn("##fbsend", ImVec2(o.x + W - bw, y), 40 * S, state == 1 ? "Sending..." : "Send",
                ok ? B_Accent : B_Ghost, I_Send) && ok) {
            bridge::send_feedback(KINDS[g_fb_kind].key, msg.substr(0, 1900), Trimmed(g_fb_contact), g_fb_log);
            g_fb_sent_shown = false;
        }
        if (state == 1) WantFrames(0.2);
        const char* note = state == 3 ? "Couldn't send it. Check your connection and try again."
            : msg.size() < 4 ? "Write a few words first."
            : "Goes to the developer's Discord. No account, no name attached.";
        Txt(Body(), 11.5f, ImVec2(o.x, y + 14 * S), state == 3 ? P.danger : P.text3, note);
        y += 40 * S;
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, y));
    ImGui::Dummy(ImVec2(1, 8 * S));
}
