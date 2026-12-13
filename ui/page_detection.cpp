// page_detection.cpp: Detection page.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// PAGE: DETECTION
// ============================================================
void PageDetection(ImVec2 o, float W)
{
    PageHeader(o, "Detection", "Finds games you haven't added yet and offers to optimize them");
    float y = o.y + 62 * S * D();
    const float rh = 58 * S * D();
    {
        ImVec2 a(o.x, y), b(o.x + W, y + rh + 8 * S);
        Card(a, b);
        bool on = g_st.detection_on;
        RowTextW = W - 120 * S;
        ImVec2 edge = Row(ImVec2(o.x + 16 * S, y + 4 * S), W - 32 * S, rh, "Auto game detection",
            "Watches the apps you open for signs of a game", true);
        RowTextW = 0;
        if (Toggle("##det", ImVec2(edge.x - 38 * S, edge.y - 11 * S), &on)) {
            bridge::set_detection(on);
            g_st.detection_on = on;
        }
        y = b.y + 14 * S;
    }
    if (g_disc_pending) {
        ImVec2 a(o.x, y), b(o.x + W, y + 64 * S);
        Card(a, b, P.warn_soft, Alpha(P.warn, 0.4f));
        std::string s = "New game found: " + g_disc_exe;
        Txt(Semi(), 13, a + ImVec2(18 * S, 14 * S), P.text, s.c_str());
        Txt(Body(), 11.5f, a + ImVec2(18 * S, 35 * S), P.text2, "Waiting for you to decide whether to add it.");
        float bw = BtnWidth("Review", I_None, nullptr);
        if (Btn("##rev", ImVec2(b.x - 16 * S - bw, a.y + 14 * S), 36 * S, "Review", B_Secondary)) OpenDiscovery();
        y = b.y + 14 * S;
    }
    {
        const char* rows[3][2] = {
            { "Fullscreen", "The app covers the whole screen. Checked instantly." },
            { "Sustained CPU load", "Above 30% CPU for 15 seconds or more." },
            { "Graphics API loaded", "The app loaded DirectX, Vulkan or OpenGL. Checked every 15 seconds." },
        };
        const float h = 44 * S + 3 * rh;
        ImVec2 a(o.x, y), b(o.x + W, y + h);
        Card(a, b);
        Txt(Semi(), 12.5f, a + ImVec2(16 * S, 13 * S), P.text, "Signals");
        const char* rule = "2 of 3 needed before it asks";
        ImVec2 rs = TextSize(Body(), 11, rule);
        Txt(Body(), 11, ImVec2(b.x - 16 * S - rs.x, a.y + 15 * S), P.text3, rule);
        DL()->AddLine(ImVec2(a.x + 16 * S, a.y + 42 * S), ImVec2(b.x - 16 * S, a.y + 42 * S), P.line_soft, 1.f);
        float ry = a.y + 42 * S;
        for (int i = 0; i < 3; ++i) {
            if (GlowAll() && g_st.detection_on) GlowDot(DL(), ImVec2(a.x + 22 * S, ry + rh * 0.5f), 4 * S, 6 * S, Alpha(P.accent, 0.5f));
            DL()->AddCircleFilled(ImVec2(a.x + 22 * S, ry + rh * 0.5f), 4 * S, g_st.detection_on ? P.accent : P.text3);
            Row(ImVec2(a.x + 38 * S, ry), W - 54 * S, rh, rows[i][0], rows[i][1], i == 2);
            ry += rh;
        }
        y = b.y + 14 * S;
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, y));
    ImGui::Dummy(ImVec2(1, 1));
}
