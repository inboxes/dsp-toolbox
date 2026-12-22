// The toolbar under the menu bar, laid out like Audacity's: large transport buttons, record and playback
// meters and an Audio Setup menu.
#include "session_ui.hpp"
#include "shell_internal.hpp"

#include <dsptb/core/settings.hpp>

#include <spdlog/spdlog.h>

#include <imgui_internal.h> // BeginViewportSideBar

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace dsptb::ui {

namespace {

constexpr uint32_t kRed = IM_COL32(190, 50, 50, 255);
constexpr float kPeakHoldSeconds = 3.0f;

enum class Glyph { Pause, Play, Stop, ToStart, ToEnd, Record, Loop };

// Icons are drawn, so they stay sharp at any scale and need no font.
void drawGlyph(ImDrawList* dl, Glyph g, ImVec2 c, float r, ImU32 col) {
    const auto bar = [&](float x0, float x1) {
        dl->AddRectFilled(ImVec2(c.x + x0 * r, c.y - r), ImVec2(c.x + x1 * r, c.y + r), col);
    };
    const auto triangle = [&](float tail, float tip) {
        dl->AddTriangleFilled(ImVec2(c.x + tail * r, c.y - r), ImVec2(c.x + tip * r, c.y),
                              ImVec2(c.x + tail * r, c.y + r), col);
    };
    switch (g) {
    case Glyph::Pause:
        bar(-0.75f, -0.2f);
        bar(0.2f, 0.75f);
        break;
    case Glyph::Play:
        triangle(-0.7f, 1.0f);
        break;
    case Glyph::Stop:
        bar(-0.9f, 0.9f);
        break;
    case Glyph::ToStart:
        bar(-0.9f, -0.55f);
        triangle(0.9f, -0.55f);
        break;
    case Glyph::ToEnd:
        triangle(-0.9f, 0.55f);
        bar(0.55f, 0.9f);
        break;
    case Glyph::Record:
        dl->AddCircleFilled(c, r, col, 32);
        break;
    case Glyph::Loop: {
        const float t = std::max(1.5f, r * 0.22f);
        dl->PathArcTo(c, r * 0.85f, 0.5f, 5.6f, 32);
        dl->PathStroke(col, 0, t);
        const ImVec2 tip(c.x + r * 0.85f * std::cos(5.6f), c.y + r * 0.85f * std::sin(5.6f));
        dl->AddTriangleFilled(ImVec2(tip.x - r * 0.1f, tip.y - r * 0.45f),
                              ImVec2(tip.x + r * 0.45f, tip.y + r * 0.3f),
                              ImVec2(tip.x - r * 0.35f, tip.y + r * 0.3f), col);
        break;
    }
    }
}

bool transportButton(const char* id, Glyph glyph, const char* tooltip, bool enabled, bool active = false) {
    const float s = dpiScale();
    const ImVec2 size(48.0f * s, 48.0f * s);
    ImGui::BeginDisabled(!enabled);
    if (active)
        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::Button(id, size);
    if (active)
        ImGui::PopStyleColor();
    const ImU32 col = glyph == Glyph::Record ? ImGui::GetColorU32(ImGui::ColorConvertU32ToFloat4(kRed))
                                             : ImGui::GetColorU32(ImGuiCol_Text);
    drawGlyph(ImGui::GetWindowDrawList(), glyph, ImVec2(p.x + size.x * 0.5f, p.y + size.y * 0.5f), 9.0f * s,
              col);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", tooltip);
    ImGui::SameLine(0.0f, 4.0f * s);
    return clicked;
}

// Returns true when the meter was clicked.
bool drawMeter(ShellContext& ctx, const char* id, const char* name, MeterState& m,
               const LevelReading& reading, ImVec2 size, const char* tooltip, bool dimmed, bool detectClip) {
    const float s = dpiScale();
    const float dt = ImGui::GetIO().DeltaTime;
    const Engine& engine = ctx.audio->engine();
    // As in Audacity, a level holds for one audio buffer; never less than a frame, so it cannot flicker.
    const float hold = std::max(dt, engine.sampleRate() ? static_cast<float>(engine.bufferFrames()) /
                                                              static_cast<float>(engine.sampleRate())
                                                        : 0.0f);
    for (int c = 0; c < 2; ++c) {
        audacity::decay(m.peak[c], dt);
        audacity::decay(m.rms[c], dt);
        audacity::maybeBumpUp(m.peak[c], reading.peak[c], hold);
        audacity::maybeBumpUp(m.rms[c], reading.rms[c], hold);
        m.holdAge[c] += dt;
        if (m.peak[c].db >= m.held[c] || m.holdAge[c] > kPeakHoldSeconds) {
            m.held[c] = m.peak[c].db;
            m.holdAge[c] = 0.0f;
        }
        if (detectClip && reading.peak[c] >= 1.0f)
            m.clipped = true;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, size);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("%s", tooltip);
    const float labelW = 40.0f * s, clipW = 8.0f * s;
    const ImVec2 a(p0.x + labelW, p0.y), b(p0.x + size.x - clipW - 2.0f * s, p0.y + size.y);
    dl->AddText(ImVec2(p0.x, p0.y + (size.y - ImGui::GetFontSize()) * 0.5f),
                ImGui::GetColorU32(dimmed ? ImGuiCol_TextDisabled : ImGuiCol_Text), name);
    dl->AddRectFilled(a, b, IM_COL32(40, 43, 51, 255), 2.0f * s);
    dl->AddRect(a, b, IM_COL32(78, 82, 94, 255), 2.0f * s);
    const auto x = [&](float db) {
        return a.x + (b.x - a.x) * std::clamp((db - audacity::leastDb) / -audacity::leastDb, 0.0f, 1.0f);
    };
    const float row = size.y * 0.5f;
    for (int c = 0; c < 2; ++c) {
        const float y0 = a.y + row * static_cast<float>(c) + 0.5f, y1 = y0 + row - 1.0f;
        dl->AddRectFilled(ImVec2(a.x, y0), ImVec2(x(m.peak[c].db), y1), IM_COL32(70, 140, 100, 255));
        dl->AddRectFilled(ImVec2(a.x, y0), ImVec2(x(m.rms[c].db), y1), IM_COL32(110, 210, 140, 255));
        if (m.held[c] > audacity::leastDb)
            dl->AddLine(ImVec2(x(m.held[c]), y0), ImVec2(x(m.held[c]), y1),
                        m.held[c] > -3.0f ? IM_COL32(240, 100, 90, 255) : IM_COL32(230, 230, 230, 255),
                        2.0f * s);
    }
    // The scale sits on top of the bars, as in Audacity.
    const float step = (b.x - a.x) > 330.0f * s ? 6.0f : 12.0f;
    for (float db = audacity::leastDb + step; db < 0.0f; db += step) {
        char text[8];
        std::snprintf(text, sizeof text, "%.0f", db);
        const ImVec2 ts = ImGui::CalcTextSize(text);
        const ImVec2 at(x(db) - ts.x * 0.5f, a.y + (size.y - ts.y) * 0.5f);
        dl->AddText(ImVec2(at.x + s, at.y + s), IM_COL32(0, 0, 0, 200), text); // readable over a full bar
        dl->AddText(at, IM_COL32(225, 230, 238, 230), text);
    }
    dl->AddRectFilled(ImVec2(b.x + 2.0f * s, a.y), ImVec2(p0.x + size.x, b.y),
                      m.clipped ? IM_COL32(230, 60, 60, 255) : IM_COL32(55, 58, 66, 255), 1.0f * s);
    if (clicked && m.clipped) {
        m.clipped = false; // clicking a lit clip light only clears it
        return false;
    }
    return clicked;
}

std::string deviceLabel(const std::vector<DeviceInfo>& devices, bool input, const std::string& id) {
    if (id.empty())
        return "System default";
    for (const DeviceInfo& d : devices)
        if (d.isInput == input && d.id == id)
            return d.name;
    return "(unavailable)";
}

void deviceMenu(ShellContext& ctx, const char* title, bool input) {
    AudioConfig cfg = ctx.audio->config();
    std::string& id = input ? cfg.inputDeviceId : cfg.outputDeviceId;
    const std::string label =
        std::string(title) + ": " + deviceLabel(ctx.setupDevices, input, id) + "###" + title;
    if (!ImGui::BeginMenu(label.c_str()))
        return;
    if (ImGui::MenuItem("System default", nullptr, id.empty()))
        chooseDevice(ctx, input, std::string());
    int i = 0;
    for (const DeviceInfo& d : ctx.setupDevices) {
        if (d.isInput != input)
            continue;
        ImGui::PushID(i++);
        if (ImGui::MenuItem(d.name.c_str(), nullptr, d.id == id))
            chooseDevice(ctx, input, d.id);
        ImGui::PopID();
    }
    ImGui::EndMenu();
}

void applyNow(ShellContext& ctx, const AudioConfig& cfg) {
    std::string err;
    ctx.editConfigInit = false; // an open Audio Settings window must not put the old choice back
    if (ctx.audio->applyConfig(cfg, err))
        applyAudioSettingsFromConfig(ctx);
    else
        notify(ctx, NoticeLevel::Error,
               "Could not apply the change (" + err + "). The previous settings were restored.");
}

void drawAudioSetupMenu(ShellContext& ctx) {
    if (!ImGui::BeginPopup("audio-setup"))
        return;
    // A new device in the middle of a take would change the file's rate, so those wait for Stop.
    const bool recording = ctx.session->recorder().active();
    const AudioConfig cfg = ctx.audio->config();
    Settings& set = *ctx.settings;
    ImGui::BeginDisabled(recording);
    if (ImGui::BeginMenu((std::string("Host: ") + backendDisplayName(cfg.backend) + "###host").c_str())) {
        for (BackendKind kind : availableBackends())
            if (ImGui::MenuItem(backendDisplayName(kind), nullptr, cfg.backend == kind) &&
                cfg.backend != kind)
                chooseHost(ctx, kind);
        ImGui::EndMenu();
    }
    deviceMenu(ctx, "Playback device", false);
    deviceMenu(ctx, "Recording device", true);
    if (ImGui::BeginMenu("Recording channels")) {
        if (ImGui::MenuItem("1 (Mono)", nullptr, set.recordChannels == 1))
            set.recordChannels = 1;
        if (ImGui::MenuItem("2 (Stereo)", nullptr, set.recordChannels != 1))
            set.recordChannels = 2;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Record")) {
        if (ImGui::MenuItem("Before the effects (microphone)", nullptr, set.recordTap != "post"))
            set.recordTap = "pre";
        if (ImGui::MenuItem("After the effects", nullptr, set.recordTap == "post"))
            set.recordTap = "post";
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Rescan audio devices"))
        listSetupDevices(ctx);
    ImGui::EndDisabled();
    if (ImGui::MenuItem("Audio settings..."))
        ctx.showAudioSettings = true;
    ImGui::EndPopup();
}

} // namespace

void listSetupDevices(ShellContext& ctx) {
    ctx.setupDevices.clear();
    std::string err;
    if (!enumerateDevices(ctx.audio->config().backend, ctx.setupDevices, err))
        notify(ctx, NoticeLevel::Warning, "Could not list the audio devices: " + err);
}

void chooseHost(ShellContext& ctx, BackendKind kind) {
    AudioConfig cfg = ctx.audio->config();
    cfg.backend = kind;
    // Device ids belong to one backend: the old choice means nothing to the new one.
    cfg.inputDeviceId.clear();
    cfg.outputDeviceId.clear();
    cfg.inputDeviceName.clear();
    cfg.outputDeviceName.clear();
    applyNow(ctx, cfg);
    listSetupDevices(ctx);
}

void chooseDevice(ShellContext& ctx, bool input, const std::string& id) {
    AudioConfig cfg = ctx.audio->config();
    (input ? cfg.inputDeviceId : cfg.outputDeviceId) = id;
    (input ? cfg.inputDeviceName : cfg.outputDeviceName).clear();
#ifdef DSPTB_HAS_ASIO
    if (cfg.backend == BackendKind::Asio) // one driver serves both directions
        cfg.inputDeviceId = cfg.outputDeviceId = id;
#endif
    applyNow(ctx, cfg);
}

void transportPause(ShellContext& ctx) {
    Recorder& rec = ctx.session->recorder();
    Engine& e = ctx.audio->engine();
    if (rec.active()) {
        rec.setPaused(!rec.paused());
        if (ctx.audio->source() == SourceKind::File && e.hasFile()) // the file pauses with the take
            rec.paused() ? e.pause() : e.play();
    } else if (e.playing())
        e.pause();
    else if (ctx.audio->source() == SourceKind::File)
        e.play();
}

void transportPlay(ShellContext& ctx) {
    Engine& e = ctx.audio->engine();
    // A file may play while the output is being recorded, but not take over from a microphone take.
    if (!e.hasFile() || (ctx.session->recorder().active() && ctx.audio->source() != SourceKind::File))
        return;
    if (ctx.audio->source() != SourceKind::File)
        switchSource(ctx, SourceKind::File);
    e.play();
}

void transportStop(ShellContext& ctx) {
    ctx.session->stopRecording();
    ctx.audio->engine().stopTransport();
}

void transportRecord(ShellContext& ctx) {
    if (ctx.session->recorder().active()) {
        ctx.session->stopRecording();
        return;
    }
    // Recording means the microphone, whatever was selected before.
    if (ctx.audio->source() != SourceKind::Mic)
        switchSource(ctx, SourceKind::Mic);
    if (ctx.audio->source() == SourceKind::Mic)
        ctx.session->startRecording(ctx.settings->recordTap == "post" ? DSPTB_TAP_POST : DSPTB_TAP_PRE);
}

void toggleInputMetering(ShellContext& ctx) {
    if (ctx.session->recorder().active())
        return; // opening or closing the microphone would cut the take
    std::string err;
    if (!ctx.audio->setInputMetering(!ctx.audio->inputMetering(), err))
        notify(ctx, NoticeLevel::Error, "Could not open the microphone: " + err);
}

void toolbarAction(ShellContext& ctx, const std::string& action) {
    const auto value = [&](const char* prefix) {
        return action.rfind(prefix, 0) == 0 ? action.substr(std::string_view(prefix).size()) : std::string();
    };
    if (action == "pause")
        transportPause(ctx);
    else if (action == "play")
        transportPlay(ctx);
    else if (action == "stop")
        transportStop(ctx);
    else if (action == "record")
        transportRecord(ctx);
    else if (action == "meter")
        toggleInputMetering(ctx);
    else if (action == "setup")
        ctx.openAudioSetupRequested = true;
    else if (action == "host:shared")
        chooseHost(ctx, BackendKind::WasapiShared);
    else if (action == "host:exclusive")
        chooseHost(ctx, BackendKind::WasapiExclusive);
    else if (!value("input:").empty())
        chooseDevice(ctx, true, value("input:"));
    else if (!value("output:").empty())
        chooseDevice(ctx, false, value("output:"));
    else
        spdlog::warn("unknown toolbar action '{}'", action);
}

void drawToolbar(ShellContext& ctx) {
    const float s = dpiScale();
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;
    // The buttons take about 540 units; in a narrower window the meters get a row of their own.
    const bool twoRows = vp->WorkSize.x < (540.0f + 260.0f) * s;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f * s, 6.0f * s));
    const bool open =
        ImGui::BeginViewportSideBar("##Toolbar", vp, ImGuiDir_Up, (twoRows ? 112.0f : 60.0f) * s, flags);
    ImGui::PopStyleVar();
    if (open) {
        AudioSession& a = *ctx.audio;
        Engine& e = a.engine();
        const Recorder& rec = ctx.session->recorder();
        const bool fileMode = a.source() == SourceKind::File;
        const bool hasFile = e.hasFile();

        if (transportButton("##pause", Glyph::Pause, "Pause", rec.active() || (hasFile && fileMode),
                            rec.paused()))
            transportPause(ctx);
        if (transportButton("##play", Glyph::Play, "Play (Space)", hasFile && !rec.active(), e.playing()))
            transportPlay(ctx);
        if (transportButton("##stop", Glyph::Stop, "Stop playing or recording",
                            rec.active() || (hasFile && fileMode)))
            transportStop(ctx);
        if (transportButton("##start", Glyph::ToStart, "Skip to start", hasFile && fileMode))
            a.seekSeconds(0.0);
        if (transportButton("##end", Glyph::ToEnd, "Skip to end", hasFile && fileMode))
            a.seekSeconds(a.durationSeconds());
        ImGui::SameLine(0.0f, 14.0f * s);
        if (transportButton("##record", Glyph::Record,
                            rec.active() ? "Stop recording" : "Record the microphone", true, rec.active()))
            transportRecord(ctx);
        ImGui::SameLine(0.0f, 14.0f * s);
        if (transportButton("##loop", Glyph::Loop, "Loop", hasFile, a.loopEnabled()))
            a.setLoopSeconds(!a.loopEnabled(), a.loopStartSeconds(), a.loopEndSeconds());

        ImGui::SameLine(0.0f, 14.0f * s);
        const ImVec2 setupSize(104.0f * s, 48.0f * s);
        if (ImGui::Button("Audio Setup", setupSize) || ctx.openAudioSetupRequested) {
            ctx.openAudioSetupRequested = false;
            listSetupDevices(ctx);
            ImGui::OpenPopup("audio-setup");
        }
        drawAudioSetupMenu(ctx);

        if (!twoRows)
            ImGui::SameLine(0.0f, 14.0f * s);
        const float width = std::max(220.0f * s, std::min(640.0f * s, ImGui::GetContentRegionAvail().x));
        const ImVec2 meterSize(width, 22.0f * s);
        ImGui::BeginGroup();
        const bool micOpen = e.captureActive();
        if (drawMeter(ctx, "##recmeter", "Rec", ctx.inputMeter, e.takeInputLevels(), meterSize,
                      micOpen ? "Microphone level" : "Click to watch the microphone level", !micOpen, true))
            toggleInputMetering(ctx);
        // The engine latches output clipping (the status bar shows it too), so this light follows it.
        const bool wasClipped = e.clipLatched();
        ctx.outputMeter.clipped = wasClipped;
        drawMeter(ctx, "##playmeter", "Play", ctx.outputMeter, e.takeOutputLevels(), meterSize,
                  "Output level", false, false);
        if (wasClipped && !ctx.outputMeter.clipped)
            e.clearClip();
        ImGui::EndGroup();
    }
    ImGui::End();
}

} // namespace dsptb::ui
