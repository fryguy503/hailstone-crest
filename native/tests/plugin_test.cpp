// SPDX-License-Identifier: MIT
#include "hailstone_plugin.h"
#include "settings.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

extern "C" std::uint32_t hailstone_plugin_abi();
extern "C" void hailstone_plugin_set_host(const PluginHostApi* api);
extern "C" void InitializePlugin();
extern "C" void ShutdownPlugin();
extern "C" void OnPulse();
extern "C" void OnBeginZone();
extern "C" void SetGameState(int state);
extern "C" void OnRemoveSpawn(std::uint32_t id);
extern "C" int OnPacket(int stream, int direction, HailstonePacket* packet);

struct HailstoneArgs { std::vector<HailstoneValue> values; };
struct HailstoneOut {
    std::string key;
    std::map<std::string, HailstoneValue> fields;
    std::map<std::string, std::string> texts;
};

namespace {

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

struct Submission {
    std::uint32_t flags;
    std::vector<std::string> labels;
};

struct FakeHost {
    static constexpr std::uint64_t frame_id = 17;
    PluginHostApi api{};
    HailstoneNameplateFn provider = nullptr;
    HailstoneCommandFn command = nullptr;
    void* provider_data = nullptr;
    void* command_data = nullptr;
    unsigned registrations = 0;
    unsigned unregistrations = 0;
    unsigned measurements = 0;
    unsigned warnings = 0;
    unsigned option_registrations = 0, menu_registrations = 0;
    unsigned native_queries = 0, storage_reads = 0;
    std::string_view native_answer;
    std::uint32_t world_flags = 0;
    HailstoneOptionGetFn option_get = nullptr;
    HailstoneOptionSetFn option_set = nullptr;
    std::uint32_t caps = HAILSTONE_CAP_READ | HAILSTONE_CAP_UI | HAILSTONE_CAP_EXTEND |
                         HAILSTONE_CAP_COMMANDS | HAILSTONE_CAP_PACKETS;
    std::vector<std::string> chat;
    std::map<std::string, HailstoneUiFn> ui_functions;
    std::vector<Submission> submitted;
    HailstoneSpawn spawn{};
    HailstoneServer server{};
    std::string character_dir;

    FakeHost() {
        api.abi = HAILSTONE_PLUGIN_ABI;
        api.size = sizeof(api);
        api.host = this;
        api.caps = [](void* data) { return static_cast<FakeHost*>(data)->caps; };
        api.log = [](void* data, int level, const char*) {
            if (level == 2) ++static_cast<FakeHost*>(data)->warnings;
        };
        api.write_chat = [](void* data, const char* text, std::uint32_t) {
            static_cast<FakeHost*>(data)->chat.emplace_back(text);
        };
        api.add_command = [](void* data, const char* name, HailstoneCommandFn fn, void* user) {
            auto& self = *static_cast<FakeHost*>(data);
            require(std::string_view(name) == "/crest" && fn, "native command registration");
            self.command = fn;
            self.command_data = user;
            return 1;
        };
        api.add_option = [](void* data, const char* name, const char*, int min, int max,
                            HailstoneOptionGetFn get, HailstoneOptionSetFn set, void*) {
            auto& self = *static_cast<FakeHost*>(data);
            require(std::string_view(name) == "enabled" && min == 0 && max == 1 && get && set,
                    "the native options panel exposes an enable switch");
            ++self.option_registrations;
            self.option_get = get;
            self.option_set = set;
            return 1;
        };
        api.add_menu = [](void* data, const char* label, const char* action) {
            require(std::string_view(label) == "Crest" && std::string_view(action) == "/crest",
                    "the Plugins menu opens Crest settings");
            ++static_cast<FakeHost*>(data)->menu_registrations;
            return 1;
        };
        api.add_ui_function = [](void* data, const char* name, HailstoneUiFn function, void*) {
            static_cast<FakeHost*>(data)->ui_functions[name] = function;
            return 1;
        };
        api.arg = [](void*, const HailstoneArgs* args, std::size_t i, HailstoneValue* value) {
            if (i >= args->values.size()) return 0;
            *value = args->values[i];
            return 1;
        };
        api.out_begin_table = [](void*, HailstoneOut*) {};
        api.out_end = [](void*, HailstoneOut*) {};
        api.out_key = [](void*, HailstoneOut* out, const char* key) { out->key = key; };
        api.out_value = [](void*, HailstoneOut* out, const HailstoneValue* value) {
            out->fields[out->key] = *value;
            if (value->kind == HAILSTONE_STRING && value->s) out->texts[out->key] = value->s;
        };
        api.nameplate_register = [](void* data, HailstoneNameplateFn fn, void* user) {
            auto& self = *static_cast<FakeHost*>(data);
            require(fn && !self.provider, "exactly one active native provider");
            ++self.registrations;
            self.provider = fn;
            self.provider_data = user;
            return 1;
        };
        api.nameplate_unregister = [](void* data) {
            auto& self = *static_cast<FakeHost*>(data);
            require(self.provider != nullptr, "unregister requires a provider");
            ++self.unregistrations;
            self.provider = nullptr;
            self.provider_data = nullptr;
            return 1;
        };
        api.nameplate_measure_text = [](void* data, const char* text, std::uint32_t length, float font_size,
                                       std::int32_t font, HailstoneNameplateTextMetrics* result) {
            auto& self = *static_cast<FakeHost*>(data);
            require(text && length && font_size >= 4 && font == 3 && result && result->size == sizeof(*result),
                    "valid borrowed text measurement");
            ++self.measurements;
            const float width = static_cast<float>(length) * font_size / 2;
            *result = {sizeof(*result), width, font_size, 0, 0, width, font_size};
            return 1;
        };
        api.nameplate_spell_icon = [](void*, std::uint32_t, HailstoneNameplateImage*) { return 0; };
        api.nameplate_submit = [](void* data, const HailstoneNameplateModel* model) {
            auto& self = *static_cast<FakeHost*>(data);
            require(model && model->size == sizeof(*model) && model->frame == frame_id &&
                    model->candidate_index == self.submitted.size(), "model identifies the current frame and candidate");
            Submission result{model->flags, {}};
            if (!(model->flags & HAILSTONE_NAMEPLATE_HIDE)) {
                require(model->commands && model->command_count && model->bounds.width > 0 && model->bounds.height > 0 &&
                        model->command_size == sizeof(HailstoneNameplateCommand),
                        "a visible model submits real geometry");
                const auto* records = static_cast<const std::byte*>(model->commands);
                for (std::uint32_t index = 0; index < model->command_count; ++index) {
                    HailstoneNameplateCommand primitive;
                    std::memcpy(&primitive, records + static_cast<std::size_t>(index) * model->command_size,
                                sizeof(primitive));
                    if (primitive.kind == HAILSTONE_NAMEPLATE_TEXT) {
                        require(primitive.text.data && primitive.text.bytes > 0, "valid borrowed command label");
                        if (primitive.color != 0)
                            result.labels.emplace_back(primitive.text.data, primitive.text.bytes);
                    }
                }
            }
            self.submitted.push_back(std::move(result));
            return 1;
        };
    }

    void run_command(const char* argument) const {
        require(command != nullptr, "command was registered");
        command(command_data, argument);
    }

    void render_frame(const void* actors, std::uint32_t count, std::uint32_t stride) {
        require(provider != nullptr, "canvas provider was registered");
        measurements = 0;
        submitted.clear();
        const HailstoneNameplateFrame frame{sizeof(HailstoneNameplateFrame), count, stride, 0, frame_id,
                                           50, 16, 14, 3, {0, 0, 800, 600}, actors};
        provider(provider_data, &frame);
    }

    void render(const HailstoneNameplateCandidate& actor) {
        render_frame(&actor, 1, sizeof(actor));
    }

    void expect_labels(std::vector<std::string> labels) const {
        auto observed = submitted.empty() ? std::vector<std::string>{} : submitted.front().labels;
        std::sort(labels.begin(), labels.end());
        std::sort(observed.begin(), observed.end());
        require(submitted.size() == 1 && submitted.front().flags == HAILSTONE_NAMEPLATE_CLICKABLE &&
                observed == labels, "visible labels match the configured display");
        require(measurements >= labels.size(), "submitted labels used the host font metrics");
    }
};

void provide_compatibility_checks(FakeHost& fake) {
    fake.api.parse = [](void* data, const char* expression, char* out, std::size_t capacity) {
        auto& self = *static_cast<FakeHost*>(data);
        require(std::string_view(expression) == "${Hailstone.NativeNameplateManager}",
                "Crest detects the capability, not the client release string");
        require(capacity > self.native_answer.size(), "compatibility probe result fits");
        ++self.native_queries;
        std::memcpy(out, self.native_answer.data(), self.native_answer.size());
        out[self.native_answer.size()] = '\0';
        return static_cast<int>(self.native_answer.size());
    };
    fake.api.world_capabilities = [](void* data) { return static_cast<FakeHost*>(data)->world_flags; };
    fake.api.character_config_dir = [](void* data, char*, std::size_t) {
        ++static_cast<FakeHost*>(data)->storage_reads;
        return 0;
    };
    fake.api.get_player = [](void*, HailstonePlayer* player) {
        player->in_zone = 1;
        player->game_state = GAMESTATE_INGAME;
        std::memcpy(player->name, "Test", sizeof("Test"));
        return 1;
    };
    fake.api.remove_command = [](void* data, const char* command_name) {
        auto& self = *static_cast<FakeHost*>(data);
        require(std::string_view(command_name) == "/crest", "retire only the Crest command");
        self.command = nullptr;
    };
}

void compatibility_yields_without_touching_settings() {
    for (const bool defer_read : {false, true}) {
        FakeHost fake;
        provide_compatibility_checks(fake);
        fake.native_answer = "TRUE";
        if (defer_read) fake.caps &= ~HAILSTONE_CAP_READ;
        hailstone_plugin_set_host(&fake.api);
        InitializePlugin();
        if (defer_read) {
            OnPulse();
            require(fake.native_queries == 0, "wait for read access before expanding a macro");
            fake.caps |= HAILSTONE_CAP_READ;
        }
        OnPulse();
        OnPulse();
        OnBeginZone();
        SetGameState(0);
        ShutdownPlugin();
        require(fake.native_queries == 1, "native presence is checked once");
        require(fake.registrations == 0 && fake.unregistrations == 0 && !fake.provider && !fake.command,
                "a native client never registers Crest's renderer or command");
        require(fake.ui_functions.empty() && fake.option_registrations == 0 && fake.menu_registrations == 0,
                "a native client never registers duplicate Crest controls");
        require(fake.storage_reads == 0, "yield before reading or changing Crest's character store");
    }
    hailstone_plugin_set_host(nullptr);
}

void compatibility_accounts_for_a_suppressed_tlo() {
    FakeHost modern;
    provide_compatibility_checks(modern);
    modern.native_answer = "NULL";
    modern.world_flags = 128u;
    hailstone_plugin_set_host(&modern.api);
    InitializePlugin();
    OnPulse();
    ShutdownPlugin();
    require(modern.native_queries == 0 && modern.registrations == 0 && !modern.command,
            "the world bit also yields when a server suppresses the Hailstone macro");
    require(modern.storage_reads == 0, "the world capability handoff keeps the old store untouched");

    FakeHost old;
    provide_compatibility_checks(old);
    old.native_answer = "NULL";
    hailstone_plugin_set_host(&old.api);
    InitializePlugin();
    require(old.registrations == 1 && old.command && old.option_get(nullptr),
            "an older client without the presence checks' positive result keeps Crest");
    old.world_flags = 128u;
    OnPulse();
    require(old.unregistrations == 1 && !old.provider && !old.command && !old.option_get(nullptr),
            "a world capability reported later retires the prior renderer and controls");
    OnPulse();
    ShutdownPlugin();
    require(old.registrations == 1 && old.unregistrations == 1, "a handoff is permanent for the loaded client");
    hailstone_plugin_set_host(nullptr);
}

void older_host_is_safe() {
    for (const auto host_size : {offsetof(PluginHostApi, nameplate_register),
                                 offsetof(PluginHostApi, nameplate_spell_icon)}) {
        FakeHost fake;
        fake.api.size = static_cast<std::uint32_t>(host_size);
        hailstone_plugin_set_host(&fake.api);
        InitializePlugin();
        OnPulse();
        OnPulse();
        require(fake.command && !fake.provider && fake.registrations == 0, "older ABI 3 keeps the stock canvas");
        require(fake.warnings == 1, "missing canvas SDK only warns once per load");
        ShutdownPlugin();
        require(fake.unregistrations == 0, "older ABI 3 had nothing to unregister");
        hailstone_plugin_set_host(nullptr);
    }
}

void extended_candidate_stride() {
    FakeHost fake;
    hailstone_plugin_set_host(&fake.api);
    InitializePlugin();

    struct FutureCandidate {
        HailstoneNameplateCandidate known;
        std::array<std::uint64_t, 4> future;
    };
    std::array<FutureCandidate, 2> actors{};
    actors[0].known.flags = HAILSTONE_NAMEPLATE_NPC | HAILSTONE_NAMEPLATE_TARGET;
    actors[0].known.spawn_id = 42;
    actors[0].known.incarnation = 17;
    actors[0].known.caption = {"First", 5};
    actors[0].known.x = 200;
    actors[0].known.y = 400;
    actors[0].known.depth = 10;
    actors[0].known.native_scale = 1;
    actors[0].future.back() = UINT64_MAX;
    actors[1].known = actors[0].known;
    actors[1].known.flags = HAILSTONE_NAMEPLATE_NPC;
    actors[1].known.spawn_id = 43;
    actors[1].known.incarnation = 18;
    actors[1].known.caption = {"Second", 6};
    actors[1].known.x = 600;
    fake.render_frame(actors.data(), static_cast<std::uint32_t>(actors.size()), sizeof(FutureCandidate));
    require(fake.submitted.size() == 2 && fake.submitted[0].labels == std::vector<std::string>{"First"} &&
            fake.submitted[1].labels == std::vector<std::string>{"Second"}, "step over extended records by the host stride");
    fake.render_frame(actors.data(), static_cast<std::uint32_t>(actors.size()), 1);
    require(fake.submitted.empty() && fake.measurements == 0, "missing candidate fields leave the stock canvas alone");

    ShutdownPlugin();
    hailstone_plugin_set_host(nullptr);
}

void captions_track_host() {
    FakeHost fake;
    hailstone_plugin_set_host(&fake.api);
    InitializePlugin();

    HailstoneNameplateCandidate actor{};
    actor.flags = HAILSTONE_NAMEPLATE_GROUP | HAILSTONE_NAMEPLATE_TARGET;
    actor.spawn_id = 42;
    actor.incarnation = 17;
    actor.spawn_name = {"Edric", 5};
    actor.x = 200;
    actor.y = 400;
    actor.depth = 10;
    actor.native_scale = 1;

    constexpr auto caption_offset = offsetof(HailstoneNameplateCandidate, cast_name) + sizeof(HailstoneNameplateString);
    alignas(HailstoneNameplateCandidate) std::array<std::byte, caption_offset + sizeof(HailstoneNameplateString)> record{};
    constexpr auto legacy_stride = static_cast<std::uint32_t>(caption_offset);
    constexpr auto extended_stride = static_cast<std::uint32_t>(record.size());
    const auto render = [&](std::string_view caption, HailstoneNameplateString secondary, std::uint32_t stride) {
        actor.caption = {caption.data(), static_cast<std::uint32_t>(caption.size())};
        std::memcpy(record.data(), &actor, caption_offset);
        std::memcpy(record.data() + caption_offset, &secondary, sizeof(secondary));
        fake.render_frame(record.data(), 1, stride);
    };
    const HailstoneNameplateString guild{"<Ice Guard>", 11};
    const std::array captions{"Edric", "Edric Vale", "Edric Vale", "Sir Edric Vale III", "Sir Edric III", "Sir Edric Vale III"};
    for (std::size_t i = 0; i < captions.size(); ++i) {
        const bool shows_guild = i == 2 || i == 3;
        render(captions[i], shows_guild ? guild : HailstoneNameplateString{}, extended_stride);
        auto expected = std::vector<std::string>{captions[i]};
        if (shows_guild) expected.emplace_back(guild.data, guild.bytes);
        fake.expect_labels(std::move(expected));
    }
    render(captions[3], guild, legacy_stride);
    fake.expect_labels({captions[3]});

    fake.api.get_spawn = [](void*, std::uint32_t id, HailstoneSpawn* out) {
        out->id = id;
        out->incarnation = 17;
        out->is_npc = 1;
        constexpr char description[] = "Shadow Knight Guildmaster";
        std::memcpy(out->last_name, description, sizeof(description));
        return 1;
    };
    actor.flags = HAILSTONE_NAMEPLATE_NPC | HAILSTONE_NAMEPLATE_TARGET;
    actor.spawn_name = {};
    render("Kara", {}, legacy_stride);
    fake.expect_labels({"Kara", "(Shadow Knight Guildmaster)"});
    render("Kara", {"(Shadow Knight Spells)", 22}, extended_stride);
    fake.expect_labels({"Kara", "(Shadow Knight Spells)"});
    render("Kara", {}, extended_stride);
    fake.expect_labels({"Kara"});
    ++actor.incarnation;
    render("Kara", {}, legacy_stride);
    fake.expect_labels({"Kara"});
    --actor.incarnation;
    actor.owner_id = 24;
    render("Kara", {}, legacy_stride);
    fake.expect_labels({"Kara"});
    render("Kara", {"(Edric's pet)", 13}, extended_stride);
    fake.expect_labels({"Kara", "(Edric's pet)"});

    ShutdownPlugin();
    hailstone_plugin_set_host(nullptr);
}

void replacement_commands_and_packets() {
    FakeHost fake;
    hailstone_plugin_set_host(&fake.api);
    InitializePlugin();
    OnPulse();
    require(fake.registrations == 1, "pulse does not register a duplicate provider");

    HailstoneNameplateCandidate actor{};
    actor.flags = HAILSTONE_NAMEPLATE_NPC | HAILSTONE_NAMEPLATE_TARGET | HAILSTONE_NAMEPLATE_HP_KNOWN |
                  HAILSTONE_NAMEPLATE_CONCEALED | HAILSTONE_NAMEPLATE_INVISIBLE | HAILSTONE_NAMEPLATE_INVISIBLE_UNDEAD;
    actor.spawn_id = 42;
    actor.incarnation = 17;
    actor.caption = {"Crypt Guardian", 14};
    actor.x = 400;
    actor.y = 400;
    actor.depth = 10;
    actor.native_scale = 1;
    actor.distance = 10;
    actor.hp_percent = 80;
    fake.render(actor);
    fake.expect_labels({"80%", "(Crypt Guardian)", "INV+IVU"});

    fake.run_command("parens");
    fake.render(actor);
    fake.expect_labels({"80%", "(Crypt Guardian)"});
    actor.flags &= ~(HAILSTONE_NAMEPLATE_CONCEALED | HAILSTONE_NAMEPLATE_INVISIBLE | HAILSTONE_NAMEPLATE_INVISIBLE_UNDEAD);
    fake.render(actor);
    fake.expect_labels({"80%", "Crypt Guardian"});

    fake.run_command("parens-tags");
    // Complete concealment snapshot for spawn 42, type IVU. The packet is only observed.
    std::array<std::uint8_t, 20> bytes{0x31, 0x43, 0x50, 0x4e, 1, 1, 1, 0, 1, 0, 0, 0,
                                      0, 0, 1, 0, 42, 0, 2, 0};
    const auto original = bytes;
    HailstonePacket packet{0x7d1d, bytes.data(), bytes.size()};
    std::array<std::uint8_t, 16> marker{0x31, 0x4d, 0x50, 0x4e, 1, 1, 1, 1, 43, 0, 0, 0, 0, 0, 0, 0};
    HailstonePacket marker_packet{0x7d1c, marker.data(), marker.size()};
    const auto server_data_active = [&] {
        HailstoneOut out;
        fake.ui_functions.at("settings")(nullptr, nullptr, &out);
        return out.fields.at("server_data").i != 0;
    };
    const auto expect_ignored = [&] {
        require(OnPacket(HAILSTONE_STREAM_ZONE, HAILSTONE_IN, &packet) == 0 &&
                OnPacket(HAILSTONE_STREAM_ZONE, HAILSTONE_IN, &marker_packet) == 0,
                "custom packets pass through");
        require(!server_data_active(), "custom indicators require the Bastion login host and world");
        fake.render(actor);
        fake.expect_labels({"80%", "Crypt Guardian"});
    };
    expect_ignored(); // An SDK with no server_info callback.
    fake.api.server_info = [](void* data, HailstoneServer* out) {
        const auto& server = static_cast<FakeHost*>(data)->server;
        if (!server.size) return 0;
        *out = server;
        return 1;
    };
    expect_ignored(); // The host has no current world.
    const auto set_identity = [&](std::string_view login, std::string_view world) {
        fake.server = {};
        fake.server.size = sizeof(fake.server);
        login.copy(fake.server.host, sizeof(fake.server.host) - 1);
        world.copy(fake.server.world, sizeof(fake.server.world) - 1);
    };
    set_identity("login.bastiongame.com.example.net", "Bastion - Production");
    expect_ignored();
    set_identity("login.bastiongame.com", "Other World");
    expect_ignored();
    set_identity("LOGIN.BASTIONGAME.COM", "Bastion - Production");
    require(OnPacket(HAILSTONE_STREAM_ZONE, HAILSTONE_OUT, &packet) == 0, "outbound packet passes through");
    fake.render(actor);
    fake.expect_labels({"80%", "Crypt Guardian"});
    require(OnPacket(HAILSTONE_STREAM_ZONE, HAILSTONE_IN, &marker_packet) == 0 && server_data_active(),
            "Bastion group marker is observed");
    require(OnPacket(HAILSTONE_STREAM_ZONE, HAILSTONE_IN, &packet) == 0 && bytes == original &&
            packet.opcode == 0x7d1d && packet.size == bytes.size() && packet.data == bytes.data(),
            "inbound observation leaves the packet untouched");
    fake.render(actor);
    fake.expect_labels({"80%", "(Crypt Guardian)", "IVU"});

    // A full same-ID replacement does not have to emit a separate despawn.
    ++actor.incarnation;
    fake.render(actor);
    fake.expect_labels({"80%", "Crypt Guardian"});
    bytes[8] = 2;
    OnPacket(HAILSTONE_STREAM_ZONE, HAILSTONE_IN, &packet);
    fake.render(actor);
    fake.expect_labels({"80%", "(Crypt Guardian)", "IVU"});
    set_identity("login.example.net", "Other World");
    expect_ignored(); // Reject new data and clear any Bastion markers still held.
    set_identity("login.bastiongame.com", "Bastion - Production");
    OnPacket(HAILSTONE_STREAM_ZONE, HAILSTONE_IN, &packet);
    require(server_data_active(), "Bastion packets resume when its world is active");

    fake.caps &= ~HAILSTONE_CAP_PACKETS;
    OnPulse();
    fake.render(actor);
    fake.expect_labels({"80%", "Crypt Guardian"});
    fake.caps |= HAILSTONE_CAP_PACKETS;
    OnPulse();
    fake.render(actor);
    fake.expect_labels({"80%", "Crypt Guardian"});

    OnBeginZone();
    OnPacket(HAILSTONE_STREAM_ZONE, HAILSTONE_IN, &packet);
    fake.render(actor);
    fake.expect_labels({"80%", "(Crypt Guardian)", "IVU"});
    SetGameState(GAMESTATE_CHARSELECT);
    require(!server_data_active(), "leaving the game clears Bastion indicators");
    fake.render(actor);
    fake.expect_labels({"80%", "Crypt Guardian"});
    SetGameState(GAMESTATE_INGAME);
    OnPacket(HAILSTONE_STREAM_ZONE, HAILSTONE_IN, &packet);
    require(server_data_active(), "Bastion packets resume after entering the game");
    OnBeginZone();
    fake.render(actor);
    fake.expect_labels({"80%", "Crypt Guardian"});

    fake.run_command("off");
    fake.render(actor);
    require(fake.submitted.empty() && fake.measurements == 0, "disabled callback leaves stock nameplates alone");
    OnPulse();
    require(fake.unregistrations == 1 && !fake.provider, "disabled provider releases registration");
    fake.run_command("on");
    OnPulse();
    require(fake.registrations == 2 && fake.provider, "re-enable registers the provider again");
    ShutdownPlugin();
    require(fake.unregistrations == 2 && !fake.provider, "plugin shutdown releases the provider");
    hailstone_plugin_set_host(nullptr);
}

void level_updates_follow_the_living_spawn() {
    FakeHost fake;
    fake.spawn.id = 0x012a;
    fake.spawn.incarnation = 17;
    fake.spawn.level = 10;
    fake.api.get_spawn = [](void* data, std::uint32_t id, HailstoneSpawn* out) {
        const auto& spawn = static_cast<FakeHost*>(data)->spawn;
        if (spawn.id != id) return 0;
        *out = spawn;
        return 1;
    };
    hailstone_plugin_set_host(&fake.api);
    InitializePlugin();

    HailstoneNameplateCandidate actor{};
    actor.flags = HAILSTONE_NAMEPLATE_TARGET | HAILSTONE_NAMEPLATE_HP_KNOWN;
    actor.spawn_id = fake.spawn.id;
    actor.incarnation = fake.spawn.incarnation;
    actor.level = fake.spawn.level;
    actor.caption = {"Edric", 5};
    actor.x = 400;
    actor.y = 400;
    actor.depth = 10;
    actor.native_scale = 1;
    actor.distance = 10;
    actor.hp_percent = 80;
    const auto expect_level = [&](std::uint32_t level) {
        fake.render(actor);
        fake.expect_labels({"Edric", "80%", "Lv " + std::to_string(level)});
    };
    expect_level(10);

    std::array<std::uint8_t, 8> bytes{0x2a, 0x01, 1, 0, 14, 0, 0, 0};
    HailstonePacket packet{0x0971, bytes.data(), bytes.size()};
    const auto receive = [&] {
        const auto original = bytes;
        const auto size = packet.size;
        require(OnPacket(HAILSTONE_STREAM_ZONE, HAILSTONE_IN, &packet) == 0 && bytes == original &&
                packet.opcode == 0x0971 && packet.data == bytes.data() && packet.size == size,
                "level packets are only observed");
    };
    OnPacket(HAILSTONE_STREAM_ZONE, HAILSTONE_OUT, &packet);
    expect_level(10);
    receive();
    expect_level(14);
    bytes[4] = 12;
    receive();
    expect_level(12);

    bytes[4] = 0;
    bytes[5] = 1;
    receive();
    bytes[5] = 0;
    receive();
    bytes[4] = 15;
    bytes[2] = 2;
    receive();
    bytes[2] = 1;
    packet.size = bytes.size() - 1;
    receive();
    packet.size = bytes.size();
    expect_level(12);

    fake.spawn.level = actor.level = 12;
    expect_level(12);
    fake.spawn.level = actor.level = 13;
    expect_level(13);

    receive();
    expect_level(15);
    actor.incarnation = ++fake.spawn.incarnation;
    expect_level(13);
    receive();
    expect_level(15);
    OnRemoveSpawn(actor.spawn_id);
    expect_level(13);
    OnBeginZone();
    receive(); // May arrive before the actor has been drawn in the new zone.
    expect_level(15);
    OnBeginZone();
    expect_level(13);
    receive();
    SetGameState(GAMESTATE_CHARSELECT);
    expect_level(13);

    receive();
    fake.caps &= ~HAILSTONE_CAP_PACKETS;
    OnPulse();
    receive();
    expect_level(13);
    ShutdownPlugin();
    hailstone_plugin_set_host(nullptr);
}

void controls_are_visible_and_share_state() {
    FakeHost fake;
    hailstone_plugin_set_host(&fake.api);
    InitializePlugin();
    OnPulse();
    require(fake.option_registrations == 1 && fake.menu_registrations == 1,
            "Crest appears in Plugins options and the Plugins menu once");
    const auto settings = [&] {
        HailstoneOut out;
        require(fake.ui_functions.at("settings")(nullptr, nullptr, &out) == 1, "the settings UI can read state");
        return out.fields;
    };
    const auto set = [&](const char* key, int kind, std::int64_t value) {
        const HailstoneArgs args{{{HAILSTONE_STRING, 0, 0, key}, {kind, value, 0, nullptr}}};
        HailstoneOut out;
        fake.ui_functions.at("set_setting")(nullptr, &args, &out);
        return out.fields.at("").i != 0;
    };
    const auto config = [&] {
        HailstoneOut out;
        fake.ui_functions.at("get_config")(nullptr, nullptr, &out);
        return crest::Settings::import(out.texts.at(""));
    };
    const auto replace = [&](const char* text) {
        const HailstoneArgs args{{{HAILSTONE_STRING, 0, 0, text}}};
        HailstoneOut out;
        fake.ui_functions.at("replace_settings")(nullptr, &args, &out);
        return out.fields.at("").i != 0;
    };
    require(!settings().at("open").i, "the settings window starts closed");
    fake.run_command("");
    require(settings().at("open").i && settings().at("available").i && !fake.chat.empty(),
            "bare /crest opens the window and reports status in chat");
    const auto original_revision = settings().at("revision").i;
    require(replace("CREST1\nconcealment_display=Name suffix\nwidth=260\ncon_name_color=true\nlevel_position=below"),
            "valid full settings are accepted");
    require(!replace("CREST1\nconcealment_display=Invalid"), "invalid settings are rejected as a unit");
    fake.run_command("status");
    const auto updated = config();
    require(updated && updated->number("width") == 260 && updated->boolean("con_name_color") &&
            updated->text("level_position") == "below" && settings().at("revision").i > original_revision &&
            fake.chat.back().find("Name suffix") != std::string::npos, "the whole panel and slash commands share settings");
    require(set("open", HAILSTONE_BOOL, 0), "settings UI can close the window");
    require(!settings().at("open").i, "closing the settings window clears native open state");
    fake.option_set(nullptr, 0);
    OnPulse();
    require(!settings().at("enabled").i && !fake.provider, "the Plugins toggle releases the provider");
    require(replace("CREST1\nenabled=true"), "settings window can re-enable the renderer");
    OnPulse();
    require(fake.option_get(nullptr) == 1 && fake.provider, "the settings window and Plugins toggle share state");
    fake.run_command("help");
    require(fake.chat.back().find("/crest on") != std::string::npos, "command help goes to chat");
    ShutdownPlugin();
    hailstone_plugin_set_host(nullptr);
}

void visibility_flags_and_scoped_revisions() {
    namespace fs = std::filesystem;
    using namespace std::chrono_literals;
    const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto workspace = fs::temp_directory_path() / ("crest-view-flags-" + suffix);
    fs::create_directories(workspace / "First");
    fs::create_directories(workspace / "Second");

    FakeHost fake;
    fake.character_dir = (workspace / "First").string();
    fake.api.get_player = [](void*, HailstonePlayer* player) {
        player->in_zone = 1;
        player->game_state = GAMESTATE_INGAME;
        std::memcpy(player->name, "SameName", sizeof("SameName"));
        return 1;
    };
    fake.api.character_config_dir = [](void* data, char* out, std::size_t capacity) {
        const auto& path = static_cast<FakeHost*>(data)->character_dir;
        if (path.size() >= capacity) return 0;
        std::memcpy(out, path.c_str(), path.size() + 1);
        return static_cast<int>(path.size());
    };
    hailstone_plugin_set_host(&fake.api);
    InitializePlugin();

    const auto invoke = [&](const char* method, const HailstoneArgs& args = {}) {
        HailstoneOut out;
        require(fake.ui_functions.at(method)(nullptr, &args, &out) == 1, "a Crest UI call returns one value");
        return out.fields;
    };
    const auto flags = [&] {
        const auto output = invoke("view_flags").at("");
        require(output.kind == HAILSTONE_INT, "view flags are an integer without a table");
        return output.i;
    };
    const auto text = [](const char* value) { return HailstoneValue{HAILSTONE_STRING, 0, 0, value}; };
    const auto initial = invoke("settings");
    require(initial.at("has_character").i && flags() == 0, "character scope alone shows no panels");
    fake.run_command("");
    require(flags() == 1, "opening Settings sets only the Settings bit");
    require(invoke("replace_settings", {{text("CREST1\npersonal_bar=true")}}).at("").i && flags() == 3,
            "enabling the personal display sets its independent visibility bit");
    const auto changed_settings = invoke("settings");
    require(changed_settings.at("revision").i > initial.at("revision").i &&
            changed_settings.at("config_revision").i > initial.at("config_revision").i &&
            changed_settings.at("profile_revision").i == initial.at("profile_revision").i &&
            changed_settings.at("scope_revision").i == initial.at("scope_revision").i,
            "settings changes only bump compatibility and configuration revisions");
    require(invoke("save_profile", {{text("Profile"), text("CREST1\npersonal_bar=true")}}).at("").i,
            "profiles may be saved in character scope");
    const auto saved_profile = invoke("settings");
    require(invoke("delete_profile", {{text("Profile")}}).at("").i, "saved profiles may be deleted");
    const auto deleted_profile = invoke("settings");
    require(deleted_profile.at("revision").i > saved_profile.at("revision").i &&
            deleted_profile.at("revision").i > changed_settings.at("revision").i &&
            deleted_profile.at("profile_revision").i > saved_profile.at("profile_revision").i &&
            saved_profile.at("profile_revision").i > changed_settings.at("profile_revision").i &&
            deleted_profile.at("config_revision").i == changed_settings.at("config_revision").i,
            "adding and deleting profiles bumps profile and compatibility revisions");

    fake.character_dir = (workspace / "Second").string();
    std::this_thread::sleep_for(260ms);
    OnPulse();
    const auto switched = invoke("settings");
    require(switched.at("scope_revision").i > deleted_profile.at("scope_revision").i &&
            switched.at("config_revision").i > deleted_profile.at("config_revision").i &&
            switched.at("profile_revision").i > deleted_profile.at("profile_revision").i && flags() == 1,
            "switching the profile path with the same player name reloads settings and revisions");
    ShutdownPlugin();
    hailstone_plugin_set_host(nullptr);
    fs::remove(workspace / "First" / "crest-settings.txt");
    fs::remove(workspace / "First");
    fs::remove(workspace / "Second");
    fs::remove(workspace);
}

void unicode_host_paths_import_and_save() {
    namespace fs = std::filesystem;
    const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto workspace = fs::temp_directory_path() / ("crest-utf8-" + suffix);
    require(fs::create_directory(workspace), "create a private Unicode settings fixture");
    struct Scratch {
        fs::path path;
        ~Scratch() { std::error_code ec; fs::remove_all(path, ec); }
    } scratch{workspace};
    const auto root = scratch.path / u8"Jos\u00e9";
    const auto plugin_dir = root / "plugin-config" / "crest";
    const auto legacy = root / "scripts" / "config" / "crest" / "crest" / "characters" / "78_79" / "5a.lua";
    fs::create_directories(plugin_dir);
    fs::create_directories(legacy.parent_path());
    require(static_cast<bool>(std::ofstream(legacy) <<
            R"(return { ["settings"] = { ["enabled"] = false }, ["version"] = 1 })"),
            "write a legacy save inside the Unicode profile");

    FakeHost fake;
    const auto utf8_dir = plugin_dir.u8string();
    fake.character_dir.assign(utf8_dir.begin(), utf8_dir.end());
    fake.api.character_config_dir = [](void* data, char* out, std::size_t capacity) {
        const auto& path = static_cast<FakeHost*>(data)->character_dir;
        if (path.size() >= capacity) return 0;
        std::memcpy(out, path.c_str(), path.size() + 1);
        return static_cast<int>(path.size());
    };
    fake.api.config_dir = fake.api.character_config_dir;
    fake.api.server_info = [](void*, HailstoneServer* server) {
        std::memcpy(server->world_host, "x", sizeof("x"));
        std::memcpy(server->world, "y", sizeof("y"));
        return 1;
    };
    fake.api.get_player = [](void*, HailstonePlayer* player) {
        player->in_zone = 1;
        player->game_state = GAMESTATE_INGAME;
        std::memcpy(player->name, "Z", sizeof("Z"));
        return 1;
    };
    hailstone_plugin_set_host(&fake.api);
    InitializePlugin();
    require(fake.option_get && !fake.option_get(nullptr), "the legacy Unicode settings path is imported");
    fake.run_command("save");
    require(fs::is_regular_file(plugin_dir / "crest-settings.txt"), "the save uses the exact Unicode path");
    ShutdownPlugin();

    fake.api.config_dir = nullptr;
    InitializePlugin();
    require(!fake.option_get(nullptr), "the native Unicode settings path is reopened");
    ShutdownPlugin();
    hailstone_plugin_set_host(nullptr);

#ifdef _WIN32
    std::string native_dir;
    try {
        native_dir = plugin_dir.string();
    } catch (const std::system_error&) {
        // The active code page may not represent this directory name.
    }
    if (!native_dir.empty())
        require(crest::host_storage_directory(native_dir) == plugin_dir,
                "existing paths reported in the Windows code page remain supported");
    require(crest::host_storage_directory(fake.character_dir + "-missing").empty(),
            "reject a Windows directory absent in both encodings");
#endif
}

} // namespace

int main() {
    try {
        require(hailstone_plugin_abi() == HAILSTONE_PLUGIN_ABI, "plugin reports its public SDK ABI");
        compatibility_yields_without_touching_settings();
        compatibility_accounts_for_a_suppressed_tlo();
        older_host_is_safe();
        extended_candidate_stride();
        captions_track_host();
        replacement_commands_and_packets();
        level_updates_follow_the_living_spawn();
        controls_are_visible_and_share_state();
        visibility_flags_and_scoped_revisions();
        unicode_host_paths_import_and_save();
        std::cout << "Crest native plugin smoke test passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Crest native plugin smoke test: " << error.what() << '\n';
        return 1;
    }
}
