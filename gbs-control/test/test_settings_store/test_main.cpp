#include <stdint.h>
#include <string.h>
#include <string>
#include <unity.h>
#include "options.h"
#include "settings-registry.h"
#include "settings-store.h"
#include "platform-caps.h"

static userOptions u;
static void appendSink(const char* t, void* ctx) { ((std::string*)ctx)->append(t); }

void setUp(void) { platformSetCaps(0xFF); memset(&u, 0, sizeof(u)); settingsApplyDefaults(u); }
void tearDown(void) {}

static void loadText(SettingScope s, const char* text, SettingsLoadReport& rep) {
    settingsLoadBegin(u, s, rep);
    std::string all(text), line;
    for (char c : all) { if (c == '\n') { settingsLoadLine(u, s, line.c_str(), rep); line.clear(); } else line += c; }
    if (!line.empty()) settingsLoadLine(u, s, line.c_str(), rep);
}

void test_serialize_device_scope_only(void) {
    std::string out;
    u.osdTheme = 2;
    settingsSerialize(u, SettingScope::Device, appendSink, &out);
    TEST_ASSERT_EQUAL_INT(0, (int)out.find("schema=2\n"));
    TEST_ASSERT_TRUE(out.find("osd.theme=light\n") != std::string::npos);
    TEST_ASSERT_TRUE(out.find("adv.brightness=") == std::string::npos);
}

void test_wifi_sleep_default_and_device_round_trip(void) {
    SettingsLoadReport rep;
    loadText(SettingScope::Device, "system.wifi_optimize=on\n", rep);
    TEST_ASSERT_EQUAL_UINT8(1, u.wifiAllowSleep);
    u.wifiAllowSleep = 0;
    std::string out;
    settingsSerialize(u, SettingScope::Device, appendSink, &out);
    TEST_ASSERT_TRUE(out.find("system.wifi_allow_sleep=off\n") != std::string::npos);
    loadText(SettingScope::Device, out.c_str(), rep);
    TEST_ASSERT_EQUAL_UINT8(0, u.wifiAllowSleep);
    TEST_ASSERT_EQUAL_UINT16(0, rep.invalid);
}

void test_round_trip_profile(void) {
    u.advBrightness = 42; u.advDnr = 1; u.presetPreference = OutputBypass;
    std::string out;
    settingsSerialize(u, SettingScope::Profile, appendSink, &out);
    userOptions saved = u;
    settingsApplyDefaults(u);
    SettingsLoadReport rep;
    loadText(SettingScope::Profile, out.c_str(), rep);
    TEST_ASSERT_EQUAL_UINT8(42, u.advBrightness);
    TEST_ASSERT_EQUAL_UINT8(1, u.advDnr);
    TEST_ASSERT_EQUAL_UINT8(OutputBypass, u.presetPreference);
    TEST_ASSERT_EQUAL_UINT16(0, rep.invalid);
    TEST_ASSERT_EQUAL_MEMORY(&saved, &u, sizeof(u));
}

void test_unknown_missing_invalid_rules(void) {
    SettingsLoadReport rep;
    loadText(SettingScope::Profile,
             "schema=1\n# comment\n\nfuture.thing=5\nadv.brightness=999\nadv.contrast = 90 \n", rep);
    TEST_ASSERT_EQUAL_UINT16(1, rep.unknown);
    TEST_ASSERT_EQUAL_UINT16(1, rep.invalid);
    TEST_ASSERT_EQUAL_UINT8(50, u.advBrightness);    // invalid → default
    TEST_ASSERT_EQUAL_UINT8(90, u.advContrast);
    TEST_ASSERT_EQUAL_UINT8(50, u.advHue);           // missing → default
    TEST_ASSERT_EQUAL_UINT16(1, rep.schema);
}

// A profile body written before menu v3: picture.peaking is unknown, sharpness keeps its default 22
void test_old_peaking_line_is_skipped(void) {
    SettingsLoadReport rep;
    loadText(SettingScope::Profile, "picture.peaking=1\npicture.scanlines=1\n", rep);
    TEST_ASSERT_EQUAL_UINT16(1, rep.unknown);
    TEST_ASSERT_EQUAL_UINT16(0, rep.invalid);
    TEST_ASSERT_EQUAL_UINT8(22, u.picSharpness);
    TEST_ASSERT_EQUAL_UINT8(1, u.wantScanlines);
}

void test_load_truncated_and_garbage_lines(void) {
    SettingsLoadReport rep;
    loadText(SettingScope::Profile, "adv.hue=20\nadv.bright\n\x01\x02=\xff\nadv.satura", rep);
    TEST_ASSERT_EQUAL_UINT8(20, u.advHue);
    TEST_ASSERT_EQUAL_UINT8(50, u.advSaturation);
}

void test_other_scope_keys_are_ignored(void) {
    SettingsLoadReport rep;
    loadText(SettingScope::Profile, "osd.theme=Light\n", rep);
    TEST_ASSERT_EQUAL_UINT8(0, u.osdTheme);   // the default (GBSC PRO) stays
    TEST_ASSERT_EQUAL_UINT16(1, rep.unknown);
}

void test_values_json(void) {
    std::string out;
    settingsValuesJson(u, true, appendSink, &out);
    TEST_ASSERT_EQUAL_CHAR('{', out.front());
    TEST_ASSERT_EQUAL_CHAR('}', out.back());
    TEST_ASSERT_TRUE(out.find("\"adv.brightness\":50") != std::string::npos);
}

void test_schema_json_has_enum_options(void) {
    std::string out;
    settingsSchemaJson(true, appendSink, &out);
    TEST_ASSERT_TRUE(out.find("\"key\":\"osd.theme\"") != std::string::npos);
    TEST_ASSERT_TRUE(out.find("{\"n\":\"Bypass\",\"v\":10,\"id\":\"bypass\"}") != std::string::npos);
    TEST_ASSERT_TRUE(out.find("\"key\":\"adv.hue\",\"type\":\"u8\",\"scope\":\"profile\",\"min\":0,\"max\":100,\"def\":50,\"caps\":1") != std::string::npos);
}

// The web serves the schema one entry at a time (a chunked response): entries compose to the same JSON (the whole
// schema does not fit the ESP heap; an entry longer than the stream buffer is sent in pieces)
void test_schema_entries_compose_to_schema(void) {
    for (int dev = 0; dev < 2; dev++) {
        std::string whole, parts = "[";
        settingsSchemaJson(dev != 0, appendSink, &whole);
        bool first = true;
        for (uint16_t n = 0; ; n++) {
            std::string e;
            if (!settingsSchemaEntry(n, dev != 0, appendSink, &e)) break;
            if (e.empty()) continue;
            if (!first) parts += ",";
            first = false;
            parts += e;
        }
        parts += "]";
        TEST_ASSERT_EQUAL_STRING(whole.c_str(), parts.c_str());
    }
}

// Entries longer than the streamer's buffer arrive whole: a 64-byte buffer is smaller than most entries
void test_schema_stream_entry_larger_than_buffer(void) {
    std::string whole;
    settingsSchemaJson(true, appendSink, &whole);
    for (size_t cap : {64u, 1u, 0u})                    // a buffer under 2 bytes is raised to 2 (the ',' and one byte)
    for (size_t chunk : {1u, 7u, 64u, 1460u}) {
        SchemaStreamer st(true, cap);
        std::string out;
        char buf[1460];
        for (int guard = 0; guard < 200000; guard++) {
            size_t n = st.fill(buf, chunk);
            if (!n) break;
            out.append(buf, n);
        }
        TEST_ASSERT_EQUAL_STRING(whole.c_str(), out.c_str());
    }
}

void test_schema_streamer_chunks(void) {
    std::string whole;
    settingsSchemaJson(true, appendSink, &whole);
    for (size_t chunk : {1u, 7u, 64u, 1460u}) {
        SchemaStreamer st(true);
        std::string out;
        char buf[1460];
        for (int guard = 0; guard < 100000; guard++) {
            size_t n = st.fill(buf, chunk);
            if (!n) break;
            out.append(buf, n);
        }
        TEST_ASSERT_EQUAL_STRING(whole.c_str(), out.c_str());
    }
}

void test_load_replaces_unavailable_option_with_default(void) {
    platformSetCaps(CAP_ORIGINAL | CAP_LED);
    SettingsLoadReport rep;
    settingsLoadBegin(u, SettingScope::Device, rep);
    settingsLoadLine(u, SettingScope::Device, "input.source=Composite", rep);
    TEST_ASSERT_EQUAL_UINT8(0, u.inputChoice);       // default Auto
    settingsLoadLine(u, SettingScope::Device, "input.source=VGA", rep);
    TEST_ASSERT_EQUAL_UINT8(3, u.inputChoice);
}

void test_load_keeps_value_of_unavailable_setting(void) {
    platformSetCaps(CAP_ORIGINAL | CAP_LED);
    SettingsLoadReport rep;
    settingsLoadBegin(u, SettingScope::Profile, rep);
    settingsLoadLine(u, SettingScope::Profile, "adv.brightness=75", rep);
    TEST_ASSERT_EQUAL_UINT8(75, u.advBrightness);
}

void test_schema_and_values_filter_by_caps_and_devmode(void) {
    platformSetCaps(CAP_ORIGINAL | CAP_LED);
    std::string schema, values;
    settingsSchemaJson(false, appendSink, &schema);
    settingsValuesJson(u, false, appendSink, &values);
    TEST_ASSERT_TRUE(schema.find("\"adv.brightness\"") == std::string::npos);
    TEST_ASSERT_TRUE(schema.find("\"dev.syncwatcher\"") == std::string::npos);
    size_t src = schema.find("\"key\":\"input.source\"");                     // the source choice drops the decoder inputs
    TEST_ASSERT_TRUE(src != std::string::npos);
    std::string srcEntry = schema.substr(src, schema.find('}', schema.find("]", src)) - src);
    TEST_ASSERT_TRUE(srcEntry.find("{\"n\":\"Composite\"") == std::string::npos);
    TEST_ASSERT_TRUE(schema.find("{\"n\":\"Bypass\",\"v\":10,\"id\":\"bypass\"}") != std::string::npos);
    TEST_ASSERT_TRUE(values.find("\"adv.brightness\"") == std::string::npos);
    TEST_ASSERT_TRUE(values.find("\"picture.scanlines\"") != std::string::npos);
    TEST_ASSERT_EQUAL_CHAR('{', values[0]);
    TEST_ASSERT_TRUE(values.find("{,") == std::string::npos);
    std::string dev;
    settingsSchemaJson(true, appendSink, &dev);
    TEST_ASSERT_TRUE(dev.find("\"dev.syncwatcher\"") != std::string::npos);
}

void test_serialize_without_schema_and_scope_crc(void) {
    std::string out;
    settingsSerializeEx(u, SettingScope::Profile, false, appendSink, &out);
    TEST_ASSERT_TRUE(out.find("schema=") == std::string::npos);
    TEST_ASSERT_TRUE(out.find("adv.brightness=") != std::string::npos);
    uint32_t a = settingsScopeCrc(u, SettingScope::Profile);
    u.osdTheme = 2;                                   // Device scope: profile CRC unchanged
    TEST_ASSERT_EQUAL_HEX32(a, settingsScopeCrc(u, SettingScope::Profile));
    u.advBrightness = 99;
    TEST_ASSERT_TRUE(a != settingsScopeCrc(u, SettingScope::Profile));
}

// A profile saved by another firmware version: keys added since are missing, keys dropped since are unknown. Loaded
// into a copy it still equals a working state that was not touched, and differs from one that was
void test_stored_scope_from_another_version_against_the_working_state(void) {
    u.advBrightness = 77;                              // a value the profile was saved with
    std::string file;
    settingsSerializeEx(u, SettingScope::Profile, false, appendSink, &file);
    size_t at = file.find("output.style_50hz=");       // as a version without this key wrote it
    TEST_ASSERT_TRUE(at != std::string::npos);
    file.erase(at, file.find('\n', at) - at + 1);
    file += "screen.full_height=1\n";                  // and with a key this version no longer has

    userOptions copy = u;
    SettingsLoadReport rep;
    settingsLoadBegin(copy, SettingScope::Profile, rep);
    std::string line;
    for (char c : file) { if (c == '\n') { settingsLoadLine(copy, SettingScope::Profile, line.c_str(), rep); line.clear(); } else line += c; }
    TEST_ASSERT_EQUAL_HEX32(settingsScopeCrc(u, SettingScope::Profile), settingsScopeCrc(copy, SettingScope::Profile));

    u.advBrightness = 78;                              // an unsaved change in the working state
    TEST_ASSERT_TRUE(settingsScopeCrc(u, SettingScope::Profile) != settingsScopeCrc(copy, SettingScope::Profile));
    u.advBrightness = 77;
    u.style50Hz = 2;                                   // or the new key away from its default
    TEST_ASSERT_TRUE(settingsScopeCrc(u, SettingScope::Profile) != settingsScopeCrc(copy, SettingScope::Profile));
}


// Files hold option ids and on/off; quantities stay numbers
void test_serialize_writes_ids(void) {
    std::string out;
    u.outputAspect = 1; u.wantScanlines = 0; u.volume = 80;
    settingsSerialize(u, SettingScope::Device, appendSink, &out);
    settingsSerialize(u, SettingScope::Profile, appendSink, &out);
    TEST_ASSERT_TRUE(out.find("output.aspect=force_4_3\n") != std::string::npos);
    TEST_ASSERT_TRUE(out.find("picture.scanlines=off\n") != std::string::npos);
    TEST_ASSERT_TRUE(out.find("audio.volume=80\n") != std::string::npos);
}

// The profile hash is the CRC of the serialised scope: the same state gives the same CRC, also after a write and load
void test_scope_crc_stable_across_serialisations(void) {
    u.outputAspect = 2; u.hdmiLimitedRange = 1; u.deintMode = 1; u.wantScanlines = 1;
    uint32_t a = settingsScopeCrc(u, SettingScope::Profile), b = settingsScopeCrc(u, SettingScope::Profile);
    TEST_ASSERT_EQUAL_HEX32(a, b);
    std::string text;
    settingsSerialize(u, SettingScope::Profile, appendSink, &text);
    userOptions back; memset(&back, 0, sizeof(back)); settingsApplyDefaults(back);
    SettingsLoadReport rep;
    settingsLoadBegin(back, SettingScope::Profile, rep);
    size_t pos = 0;
    while (pos < text.size()) {
        size_t e = text.find('\n', pos); if (e == std::string::npos) e = text.size();
        std::string line = text.substr(pos, e - pos); pos = e + 1;
        if (!line.empty()) settingsLoadLine(back, SettingScope::Profile, line.c_str(), rep);
    }
    TEST_ASSERT_EQUAL_UINT(0, rep.invalid);
    TEST_ASSERT_EQUAL_HEX32(a, settingsScopeCrc(back, SettingScope::Profile));
}



// Schema options carry the id that files hold, next to the label and the value
void test_schema_options_have_ids(void) {
    std::string schema;
    settingsSchemaJson(true, appendSink, &schema);
    TEST_ASSERT_TRUE(schema.find("{\"n\":\"Force 4:3\",\"v\":1,\"id\":\"force_4_3\"}") != std::string::npos);
    TEST_ASSERT_TRUE(schema.find("\"id\":\"ntsc_wn3\"") != std::string::npos);
    TEST_ASSERT_TRUE(schema.find("{\"n\":\"PAL-Nc 7.5IRE\",\"v\":10,\"id\":\"pal_nc_7_5_ire\"}") != std::string::npos);
}


int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_schema_options_have_ids);
    RUN_TEST(test_serialize_writes_ids);
    RUN_TEST(test_scope_crc_stable_across_serialisations);
    RUN_TEST(test_serialize_device_scope_only);
    RUN_TEST(test_wifi_sleep_default_and_device_round_trip);
    RUN_TEST(test_round_trip_profile);
    RUN_TEST(test_unknown_missing_invalid_rules);
    RUN_TEST(test_old_peaking_line_is_skipped);
    RUN_TEST(test_load_truncated_and_garbage_lines);
    RUN_TEST(test_other_scope_keys_are_ignored);
    RUN_TEST(test_values_json);
    RUN_TEST(test_schema_json_has_enum_options);
    RUN_TEST(test_load_replaces_unavailable_option_with_default);
    RUN_TEST(test_load_keeps_value_of_unavailable_setting);
    RUN_TEST(test_schema_and_values_filter_by_caps_and_devmode);
    RUN_TEST(test_serialize_without_schema_and_scope_crc);
    RUN_TEST(test_stored_scope_from_another_version_against_the_working_state);
    RUN_TEST(test_schema_entries_compose_to_schema);
    RUN_TEST(test_schema_streamer_chunks);
    RUN_TEST(test_schema_stream_entry_larger_than_buffer);
    return UNITY_END();
}
