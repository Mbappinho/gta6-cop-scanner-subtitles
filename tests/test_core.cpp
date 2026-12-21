#include <cassert>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "config.h"
#include "dictionary.h"
#include "subtitle_controller.h"
#include "text_sanitizer.h"

namespace {

int g_tests_run = 0;
int g_tests_failed = 0;

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] line " << line << ": " << expr << "\n";
        ++g_tests_failed;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

void run_test(const char* name, void (*fn)()) {
    ++g_tests_run;
    const int before = g_tests_failed;
    fn();
    if (g_tests_failed == before) {
        std::cout << "[PASS] " << name << "\n";
    } else {
        std::cout << "[FAIL] " << name << "\n";
    }
}

void test_sanitizer_accents_and_controls() {
    // Includes ASCII control chars, tab/newline, DEL, and UTF-8 C1 control (U+0085 = C2 85)
    const std::string raw = "  \t[H\xC3\xA9lico]\n\x01  V\xC3\xA9hicule\x7F\xC2\x85  rouge \r\n\xC3\xA0  gauche\xC2\x9F!  ";
    const std::string clean = copsub::sanitize_subtitle_utf8(raw);
    CHECK(clean == "[Hélico] Véhicule rouge à gauche!");

    const std::string french = "é à ç œ ê î û É À Ç";
    CHECK(copsub::sanitize_subtitle_utf8(french) == french);
    CHECK(copsub::count_utf8_codepoints(french) == 19);
}

void test_sanitizer_utf8_boundary_truncation() {
    // Repeat "é" (2 bytes each) 300 times = 600 bytes
    std::string input;
    for (int i = 0; i < 300; ++i) input += "\xC3\xA9";

    const std::string out = copsub::sanitize_subtitle_utf8(input, 509);
    // 509 bytes cannot fit 255 * 2 = 510, so must back off cleanly to 508 bytes (254 codepoints)
    CHECK(out.size() == 508);
    CHECK(copsub::count_utf8_codepoints(out) == 254);

    // 4-byte emoji truncation test (U+1F694 = F0 9F 9A 94)
    std::string four = "abc\xF0\x9F\x9A\x94";
    CHECK(copsub::sanitize_subtitle_utf8(four, 5) == "abc");
    CHECK(copsub::sanitize_subtitle_utf8(four, 6) == "abc");
    CHECK(copsub::sanitize_subtitle_utf8(four, 7) == four);

    // Only control chars -> empty string
    CHECK(copsub::sanitize_subtitle_utf8("\x01\x02\t\n\x7F\xC2\x80").empty());
}

void test_config_parsing_and_clamping() {
    const char* ini = R"(
        ; comment line
        # another comment
        [general]
        enabled = false
        show_speaker_prefix = 0
        prefix_dispatch = [Q.G.]
        prefix_officer = "[Unité]"
        prefix_heli = [Air]
        prefix_default = [Radio]
        dictionary_file = custom-fr.json
        min_duration_ms = 100
        max_duration_ms = 50
        ms_per_char = 999
        only_when_audible = false
        include_nearby_npc_radio = true
        debug_log = true
        debug_show_unmapped = yes
        unknown_key = ignored
    )";
    const copsub::ModConfig cfg = copsub::parse_config_ini(ini);
    CHECK(cfg.enabled == false);
    CHECK(cfg.show_speaker_prefix == false);
    CHECK(cfg.prefix_dispatch == "[Q.G.]");
    CHECK(cfg.prefix_officer == "[Unité]");
    CHECK(cfg.prefix_heli == "[Air]");
    CHECK(cfg.prefix_default == "[Radio]");
    CHECK(cfg.dictionary_file == "custom-fr.json");
    CHECK(cfg.min_duration_ms == 500);
    CHECK(cfg.max_duration_ms == 500);
    CHECK(cfg.ms_per_char == 200);
    CHECK(cfg.only_when_audible == false);
    CHECK(cfg.include_nearby_npc_radio == true);
    CHECK(cfg.debug_log == true);
    CHECK(cfg.debug_show_unmapped == true);

    // Missing file returns defaults safely
    const copsub::ModConfig def = copsub::load_config_file("C:\\nonexistent\\missing-copsub.ini");
    CHECK(def.enabled == true);
    CHECK(def.prefix_heli == "[Hélico]");
    CHECK(def.min_duration_ms == 2500);
    CHECK(def.max_duration_ms == 9000);
    CHECK(def.ms_per_char == 65);
    CHECK(def.only_when_audible == true);
    CHECK(def.include_nearby_npc_radio == false);
    CHECK(def.debug_log == false);

    // Malformed lines do not crash
    const copsub::ModConfig bad = copsub::parse_config_ini("no_equals_here\nmin_duration_ms = notanumber\n=val\n");
    CHECK(bad.min_duration_ms == 2500);
}

void test_dictionary_lookup_and_roles() {
    const char* json = R"({
        "schema": "cop-scanner-dict.v1",
        "voices": {
            "0x835CDDD7": "dispatch",
            "0x11111111": "officer",
            "0x22222222": "heli"
        },
        "phrases": {
            "0x00000001": "véhicule sportif rouge",
            "0x00000002": "signalé vers",
            "0x00000003": "Ocean Beach ."
        },
        "sentences": {
            "0x000000AA+0x000000BB": "Toutes les unités, suspect armé à Vice Beach !"
        }
    })";
    copsub::ScannerDictionary dict;
    std::string err;
    CHECK(dict.load_from_string(json, &err));
    CHECK(err.empty());
    CHECK(dict.voice_count() == 3);
    CHECK(dict.phrase_count() == 3);
    CHECK(dict.sentence_count() == 1);

    CHECK(dict.resolve_role(0x835CDDD7u) == copsub::SpeakerRole::Dispatch);
    CHECK(dict.resolve_role(0x11111111u) == copsub::SpeakerRole::Officer);
    CHECK(dict.resolve_role(0x22222222u) == copsub::SpeakerRole::Heli);
    CHECK(dict.resolve_role(0xDEADBEEFu) == copsub::SpeakerRole::Default);

    // Exact sentence override wins over fragments
    const std::vector<copsub::PhraseEntry> exact_seq = {
        {0x835CDDD7u, 0x000000AAu, 0, 0},
        {0x835CDDD7u, 0x000000BBu, 0, 0},
    };
    const auto exact = dict.translate_sentence(exact_seq);
    CHECK(exact.has_value());
    CHECK(*exact == "Toutes les unités, suspect armé à Vice Beach !");

    // Fragment assembly with punctuation cleanup and ASCII start capitalization
    const std::vector<copsub::PhraseEntry> frag_seq = {
        {0x835CDDD7u, 0x00000001u, 0, 0},
        {0x835CDDD7u, 0x00000000u, 0, 0},
        {0x835CDDD7u, 0x00000002u, 0, 0},
        {0x835CDDD7u, 0x00000003u, 0, 0},
    };
    const auto assembled = dict.translate_sentence(frag_seq);
    CHECK(assembled.has_value());
    CHECK(*assembled == "Véhicule sportif rouge signalé vers Ocean Beach.");

    // Unmapped hashes return nullopt (no raw hex shown in normal mode)
    const std::vector<copsub::PhraseEntry> unknown_seq = {
        {0x835CDDD7u, 0xCAFEBABEu, 0, 0},
    };
    CHECK(!dict.translate_sentence(unknown_seq).has_value());

    CHECK(copsub::ScannerDictionary::format_hex(0x0000ABCDu) == "0x0000ABCD");
}

void test_dictionary_v2_exact_slots_templates() {
    const char* json = R"({
        "schema": "cop-scanner-dict.v2",
        "voices": {
            "0x0000E53A": "dispatch",
            "0x0000E537": "dispatch"
        },
        "exact": {
            "Attention all units.": "Attention à toutes les unités.",
            "Please be advised.": "Veuillez noter."
        },
        "slots": {
            "crime": {
                "an armed assault": "une agression armée",
                "an animal assault": "une attaque d'animal"
            },
            "desc": {
                "athletic": "athlétique",
                "in their 20s": "dans la vingtaine"
            }
        },
        "templates": [
            {
                "en": "Suspect is {desc1}, {desc2}.",
                "fr": "Le suspect est {desc1}, {desc2}."
            },
            {
                "en": "We appear to have {crime} in {area}.",
                "fr": "Nous aurions {crime} à {area}."
            },
            {
                "en": "We have calls coming in reporting {crime} near {location}.",
                "fr": "Plusieurs appels signalent {crime} près de {location}."
            },
            {
                "en": "{unit} have you arrived on scene?",
                "fr": "{unit}, êtes-vous arrivé sur place ?"
            },
            {
                "en": "We have {crime} in {area}.",
                "fr": "Court: {crime} à {area}."
            }
        ]
    })";
    // Also map desc1/desc2 via separate slot groups in test
    copsub::ScannerDictionary dict;
    std::string err;
    CHECK(dict.load_from_string(json, &err));
    CHECK(err.empty());
    CHECK(dict.exact_count() == 2);
    CHECK(dict.template_count() == 5);
    CHECK(dict.slot_group_count() == 2);

    // Case-insensitive exact lookup
    const auto ex = dict.translate_english("attention all units.");
    CHECK(ex.has_value());
    CHECK(*ex == "Attention à toutes les unités.");

    // Specific template wins over shorter overlapping one
    const auto t1 = dict.translate_english("We appear to have an armed assault in Bayside.");
    CHECK(t1.has_value());
    CHECK(*t1 == "Nous aurions une agression armée à Bayside.");

    // Address connector replacement ("on" -> "sur")
    const auto t2 = dict.translate_english(
        "We have calls coming in reporting an armed assault near Uncle Jack's Liquor on Velo Fino Dr.");
    CHECK(t2.has_value());
    CHECK(*t2 == "Plusieurs appels signalent une agression armée près de Uncle Jack's Liquor sur Velo Fino Dr.");

    // Dynamic callsign preserved
    const auto t3 = dict.translate_english("8-4-7 have you arrived on scene?");
    CHECK(t3.has_value());
    CHECK(*t3 == "8-4-7, êtes-vous arrivé sur place ?");

    // Multi-phrase list: all translated -> joined
    const auto list_ok = dict.translate_english_list({
        "Attention all units.",
        "We appear to have an armed assault in Bayside.",
    });
    CHECK(list_ok.has_value());
    CHECK(*list_ok == "Attention à toutes les unités. Nous aurions une agression armée à Bayside.");

    // Multi-phrase list: one missing -> nullopt
    const auto list_miss = dict.translate_english_list({
        "Attention all units.",
        "Unknown random radio line.",
    });
    CHECK(!list_miss.has_value());

    // Malformed templates array fails cleanly
    copsub::ScannerDictionary bad_dict;
    CHECK(!bad_dict.load_from_string(R"({"templates":[{"en":"no placeholder","fr":"x"}]})", &err));
    CHECK(!err.empty());
}

void test_dictionary_v2_desc_slots() {
    const char* json = R"({
        "schema": "cop-scanner-dict.v2",
        "slots": {
            "desc1": {"athletic": "athlétique"},
            "desc2": {"in their 20s": "dans la vingtaine"}
        },
        "templates": [
            {"en": "Suspect is {desc1}, {desc2}.", "fr": "Le suspect est {desc1}, {desc2}."}
        ]
    })";
    copsub::ScannerDictionary dict;
    std::string err;
    CHECK(dict.load_from_string(json, &err));
    const auto res = dict.translate_english("Suspect is athletic, in their 20s.");
    CHECK(res.has_value());
    CHECK(*res == "Le suspect est athlétique, dans la vingtaine.");
}

void test_dictionary_v2_adjacent_slots_and_prepositions() {
    const char* json = R"({
        "schema": "cop-scanner-dict.v2",
        "slots": {
            "a color": {
                "a blue": "bleu",
                "a light blue": "bleu clair"
            },
            "automobile class": {
                "sports car": "sportive",
                "classic sports car": "sportive classique"
            },
            "direction bound": {
                "northbound": "direction nord"
            },
            "a crime": {
                "an armed assault": "une agression armée"
            }
        },
        "templates": [
            {
                "en": "Suspect is driving {a color} {automobile class} traveling {direction bound}.",
                "fr": "Le suspect conduit une {automobile class} {a color}, {direction bound}."
            },
            {
                "en": "Reports of {a crime} {in area}.",
                "fr": "Signalements d'{a crime} {in area}."
            },
            {
                "en": "Activity {near location}.",
                "fr": "Activité {near location}."
            },
            {
                "en": "Units going {at location}.",
                "fr": "Unités en route vers {at location}."
            },
            {
                "en": "Go to {area} in {street}.",
                "fr": "Allez à {area} sur {street}."
            }
        ],
        "exact": {
            "Go to le QG.": "Direction à le QG.",
            "Report of un vol.": "Signalement de un vol.",
            "Leave de le secteur.": "Quittez de le secteur."
        }
    })";
    copsub::ScannerDictionary dict;
    std::string err;
    CHECK(dict.load_from_string(json, &err));
    CHECK(err.empty());

    // Multi-word adjacent slot splitting (longest-first: "a light blue" + "classic sports car")
    const auto r1 = dict.translate_english(
        "Suspect is driving a light blue classic sports car traveling Northbound.");
    CHECK(r1.has_value());
    CHECK(*r1 == "Le suspect conduit une sportive classique bleu clair, direction nord.");

    // {in area} preposition handling: County vs city
    const auto r2 = dict.translate_english("Reports of an armed assault in Vice-Dale County.");
    CHECK(r2.has_value());
    CHECK(*r2 == "Signalements d'une agression armée dans le Vice-Dale County.");

    const auto r3 = dict.translate_english("Reports of an armed assault in Bayside.");
    CHECK(r3.has_value());
    CHECK(*r3 == "Signalements d'une agression armée à Bayside.");

    // {near location} preposition & address connectors
    const auto r4 = dict.translate_english("Activity near Ocean View Hotel on Shore Dr.");
    CHECK(r4.has_value());
    CHECK(*r4 == "Activité près de Ocean View Hotel sur Shore Dr.");

    // Backtracking when literal " in " appears twice
    const auto r5 = dict.translate_english("Go to Inn in Little Cuba in Main St.");
    CHECK(r5.has_value());

    // French contraction cleanup via template substitution
    const char* json_c = R"({
        "schema": "cop-scanner-dict.v2",
        "slots": {
            "x": {"one": "le secteur"},
            "y": {"two": "un suspect"}
        },
        "templates": [
            {"en": "Go {x} with {y}.", "fr": "Allez à {x} près de {y}."},
            {"en": "Look {x}.", "fr": "Vérifiez de {x}."}
        ]
    })";
    copsub::ScannerDictionary dc;
    CHECK(dc.load_from_string(json_c, &err));
    const auto rc1 = dc.translate_english("Go one with two.");
    CHECK(rc1.has_value());
    CHECK(*rc1 == "Allez au secteur près d'un suspect.");
    const auto rc2 = dc.translate_english("Look one.");
    CHECK(rc2.has_value());
    CHECK(*rc2 == "Vérifiez du secteur.");
}

void test_dictionary_v2_passthrough_and_multilang() {
    std::string err;

    // 1. English passthrough returns cleaned live English text verbatim and honors exact overrides
    const char* en_json = R"json({
        "schema": "cop-scanner-dict.v2",
        "language": "en",
        "passthrough": true,
        "voices": {"0x0000E53A": "dispatch", "0x0000E536": "heli"},
        "exact": {"10-4": "10-4 (Copy)"}
    })json";
    copsub::ScannerDictionary en_dict;
    CHECK(en_dict.load_from_string(en_json, &err));
    CHECK(en_dict.language() == "en");
    CHECK(en_dict.is_passthrough() == true);

    const auto en_line = en_dict.translate_english("  suspect on foot ,  headed East.  ");
    CHECK(en_line.has_value());
    CHECK(*en_line == "Suspect on foot, headed East.");

    const auto en_override = en_dict.translate_english("10-4");
    CHECK(en_override.has_value());
    CHECK(*en_override == "10-4 (Copy)");

    // 2. Non-French language with custom location_rules does NOT inject French contractions
    const char* es_json = R"({
        "schema": "cop-scanner-dict.v2",
        "language": "es",
        "location_rules": {
            "in": "en ",
            "in_county": "en el ",
            "on": "en ",
            "on_the": "en ",
            "on_the_plural": "en las ",
            "at": "en ",
            "at_the": "en ",
            "near": "cerca de ",
            "downtown": "en el centro",
            "connector_on": " en ",
            "connector_and": " y "
        },
        "slots": {
            "x": {"one": "el sector"}
        },
        "templates": [
            {"en": "Incident {in area}.", "fr": "Incidente {in area}."},
            {"en": "Check {x}.", "fr": "Revisar de le {x}."}
        ]
    })";
    copsub::ScannerDictionary es_dict;
    CHECK(es_dict.load_from_string(es_json, &err));
    CHECK(es_dict.language() == "es");
    CHECK(es_dict.is_passthrough() == false);

    const auto es_on = es_dict.translate_english("Incident on Goose Key.");
    CHECK(es_on.has_value());
    CHECK(*es_on == "Incidente en Goose Key.");

    const auto es_dt = es_dict.translate_english("Incident Downtown.");
    CHECK(es_dt.has_value());
    CHECK(*es_dt == "Incidente en el centro.");

    const auto es_near = es_dict.translate_english("Incident near Main St on Oak Ave.");
    CHECK(es_near.has_value());
    CHECK(*es_near == "Incidente cerca de Main St en Oak Ave.");

    const auto es_no_fr_contraction = es_dict.translate_english("Check one.");
    CHECK(es_no_fr_contraction.has_value());
    CHECK(*es_no_fr_contraction == "Revisar de le el sector.");

    // 3. Non-French language without location_rules leaves location untouched
    const char* de_json = R"({
        "schema": "cop-scanner-dict.v2",
        "language": "de",
        "templates": [
            {"en": "Incident {in area}.", "fr": "Vorfall {in area}."}
        ]
    })";
    copsub::ScannerDictionary de_dict;
    CHECK(de_dict.load_from_string(de_json, &err));
    const auto de_loc = de_dict.translate_english("Incident on Goose Key.");
    CHECK(de_loc.has_value());
    CHECK(*de_loc == "Vorfall on Goose Key.");
}

void test_dictionary_unicode_and_malformed() {
    copsub::ScannerDictionary dict;
    std::string err;
    CHECK(!dict.load_from_string("{invalid json", &err));
    CHECK(!err.empty());
    CHECK(dict.phrase_count() == 0);

    // Valid Unicode escape (\u00E9 = é)
    const char* uni = R"({"phrases":{"0x00000010":"renforts demand\u00E9s"}})";
    err.clear();
    CHECK(dict.load_from_string(uni, &err));
    const auto res = dict.translate_sentence({{0, 0x10, 0, 0}});
    CHECK(res.has_value());
    CHECK(*res == "Renforts demandés");

    // Missing file fails cleanly without throwing
    CHECK(!dict.load_from_file("C:\\nonexistent\\missing-dict.json", &err));
}

struct FakeBackendState {
    uint32_t next_handle = 1;
    std::vector<std::string> shown;
    std::vector<int32_t> durations;
    std::vector<uint32_t> cleared;
    int subtitle_count = 0;
    bool conversation_playing = false;
};

copsub::SubtitleBackend make_fake_backend(FakeBackendState& st) {
    copsub::SubtitleBackend b;
    b.show_subtitle = [&st](const char* text, int32_t ms) -> uint32_t {
        st.shown.emplace_back(text);
        st.durations.push_back(ms);
        return st.next_handle++;
    };
    b.clear_subtitle = [&st](uint32_t handle) -> int {
        st.cleared.push_back(handle);
        return 1;
    };
    b.get_subtitle_count = [&st]() -> int { return st.subtitle_count; };
    b.is_scripted_conversation_playing = [&st]() -> bool { return st.conversation_playing; };
    return b;
}

void test_subtitle_controller_normal_and_cancel() {
    copsub::ModConfig cfg;
    FakeBackendState st;
    copsub::SubtitleController ctrl(cfg, make_fake_backend(st));

    // Cancel when nothing active must NOT call clear_subtitle(0)
    ctrl.on_cancel_all(100);
    CHECK(st.cleared.empty());

    ctrl.submit("[Dispatch]\n Suspect \t en fuite!", 1000);
    CHECK(st.shown.size() == 1);
    CHECK(st.shown[0] == "[Dispatch] Suspect en fuite!");
    CHECK(ctrl.active_handle() == 1);
    CHECK(st.durations[0] >= cfg.min_duration_ms && st.durations[0] <= cfg.max_duration_ms);

    // Cancel clears handle 1
    ctrl.on_cancel_all(1200);
    CHECK(st.cleared.size() == 1);
    CHECK(st.cleared[0] == 1);
    CHECK(ctrl.active_handle() == 0);
}

void test_subtitle_controller_official_priority_and_defer() {
    copsub::ModConfig cfg;
    FakeBackendState st;
    copsub::SubtitleController ctrl(cfg, make_fake_backend(st));

    // Official subtitle already visible (count > 0 while active_handle == 0)
    st.subtitle_count = 1;
    ctrl.submit("[Police] Visuel perdu.", 1000);
    CHECK(st.shown.empty());
    CHECK(ctrl.active_handle() == 0);

    // Still busy at +1000ms
    ctrl.tick(2000);
    CHECK(st.shown.empty());

    // Official subtitle clears within TTL -> deferred subtitle shows
    st.subtitle_count = 0;
    ctrl.tick(2500);
    CHECK(st.shown.size() == 1);
    CHECK(st.shown[0] == "[Police] Visuel perdu.");
    CHECK(ctrl.active_handle() == 1);

    // If scripted conversation starts while our subtitle is active, clear ours immediately
    st.conversation_playing = true;
    st.subtitle_count = 1;
    ctrl.tick(2600);
    CHECK(st.cleared.size() == 1);
    CHECK(st.cleared[0] == 1);
    CHECK(ctrl.active_handle() == 0);

    // Pending expired after 2500ms TTL should not appear later
    ctrl.submit("[Hélico] On le suit.", 3000);
    st.conversation_playing = false;
    st.subtitle_count = 0;
    ctrl.tick(6000);
    CHECK(st.shown.size() == 1);
}

void test_dictionary_v2_strict_slots_and_locations() {
    const char* json = R"({
        "schema": "cop-scanner-dict.v2",
        "slots": {
            "suspect state": {
                "armed": "armé",
                "fleeing": "en fuite"
            },
            "unit name": {
                "air one": "Unité aérienne 1"
            },
            "building name": {
                "hospital": "l'hôpital"
            }
        },
        "templates": [
            {"en": "Suspect is {suspect state}.", "fr": "Le suspect est {suspect state}."},
            {"en": "Suspect on {street}.", "fr": "Suspect sur {street}."},
            {"en": "Copy {unit name}.", "fr": "Bien reçu {unit name}."},
            {"en": "Incident {in area}.", "fr": "Incident {in area}."},
            {"en": "Suspect spotted {at location}.", "fr": "Suspect repéré {at location}."}
        ]
    })";
    copsub::ScannerDictionary dict;
    std::string err;
    CHECK(dict.load_from_string(json, &err));
    CHECK(err.empty());

    // Closed slot must NOT fall back to half-English mangled output
    CHECK(!dict.translate_english("Suspect is armed with a rifle.").has_value());

    // Hybrid unit name translates known air units and preserves dynamic callsigns
    const auto u1 = dict.translate_english("Copy air one.");
    CHECK(u1.has_value());
    CHECK(*u1 == "Bien reçu Unité aérienne 1.");
    const auto u2 = dict.translate_english("Copy 7-2-4.");
    CHECK(u2.has_value());
    CHECK(*u2 == "Bien reçu 7-2-4.");

    // Location prepositions: on, on the ... Islands, Downtown, at the <building> in <area>
    const auto l1 = dict.translate_english("Incident on Goose Key.");
    CHECK(l1.has_value());
    CHECK(*l1 == "Incident sur Goose Key.");

    const auto l2 = dict.translate_english("Incident on the Rialto Islands.");
    CHECK(l2.has_value());
    CHECK(*l2 == "Incident sur les Rialto Islands.");

    const auto l3 = dict.translate_english("Incident Downtown.");
    CHECK(l3.has_value());
    CHECK(*l3 == "Incident en centre-ville.");

    const auto l4 = dict.translate_english("Suspect spotted at the hospital in Bayside.");
    CHECK(l4.has_value());
    CHECK(*l4 == "Suspect repéré à l'hôpital à Bayside.");

    // Direct object pronouns "le" / "les" must NOT contract after "de"
    const char* json_pron = R"({
        "schema": "cop-scanner-dict.v2",
        "slots": {
            "suspect object pronoun": {"him": "le", "them": "les"},
            "a weapon class": {"a rifle": "un fusil"}
        },
        "templates": [
            {"en": "Just clocked {suspect object pronoun} doing {speed}.", "fr": "Je viens de {suspect object pronoun} flasher à {speed}."},
            {"en": "Suspect is armed with {a weapon class}", "fr": "Le suspect est armé : {a weapon class}."}
        ]
    })";
    copsub::ScannerDictionary dp;
    CHECK(dp.load_from_string(json_pron, &err));
    const auto p1 = dp.translate_english("Just clocked him doing 110mph.");
    CHECK(p1.has_value());
    CHECK(*p1 == "Je viens de le flasher à 110mph.");
    const auto p2 = dp.translate_english("Just clocked them doing 110mph.");
    CHECK(p2.has_value());
    CHECK(*p2 == "Je viens de les flasher à 110mph.");
    // Runtime trailing period matches template without trailing period
    const auto w1 = dp.translate_english("Suspect is armed with a rifle.");
    CHECK(w1.has_value());
    CHECK(*w1 == "Le suspect est armé : un fusil.");
}

void test_subtitle_controller_delayed_scheduling() {
    copsub::ModConfig cfg;
    FakeBackendState st;
    copsub::SubtitleController ctrl(cfg, make_fake_backend(st));

    // Delayed line must wait until now + delay_ms
    ctrl.submit_delayed("[Dispatch] Suspect armé.", 1500, 1000);
    CHECK(st.shown.empty());
    CHECK(ctrl.scheduled_count() == 1);

    ctrl.tick(2499);
    CHECK(st.shown.empty());

    ctrl.tick(2500);
    CHECK(st.shown.size() == 1);
    CHECK(st.shown[0] == "[Dispatch] Suspect armé.");
    CHECK(ctrl.scheduled_count() == 0);

    // Immediate delay=0 line must show without wiping a future scheduled line
    ctrl.submit_delayed("[Hélico] Visuel en approche.", 2000, 3000);
    ctrl.submit_delayed("[Dispatch] Urgence.", 0, 3100);
    CHECK(st.shown.size() == 2);
    CHECK(st.shown[1] == "[Dispatch] Urgence.");
    CHECK(ctrl.scheduled_count() == 1);

    // Cancel clears scheduled items before they fire
    ctrl.on_cancel_all(3500);
    CHECK(ctrl.scheduled_count() == 0);
    ctrl.tick(6000);
    CHECK(st.shown.size() == 2);

    // Official busy defers a due delayed item into pending TTL queue
    ctrl.submit_delayed("[Dispatch] Renforts.", 1000, 7000);
    st.subtitle_count = 1;
    st.conversation_playing = true;
    ctrl.tick(8000);
    CHECK(st.shown.size() == 2);
    CHECK(ctrl.scheduled_count() == 0);

    st.conversation_playing = false;
    st.subtitle_count = 0;
    ctrl.tick(8500);
    CHECK(st.shown.size() == 3);
    CHECK(st.shown[2] == "[Dispatch] Renforts.");
}

void test_subtitle_controller_audibility_filter() {
    copsub::ModConfig cfg;
    FakeBackendState st;
    bool audible_fe = true;
    bool audible_pos = false;
    copsub::SubtitleBackend b = make_fake_backend(st);
    b.is_audible = [&audible_fe, &audible_pos](uint8_t route_mask) -> bool {
        return ((route_mask & copsub::kRouteFe) != 0 && audible_fe) ||
               ((route_mask & copsub::kRoutePos) != 0 && audible_pos);
    };
    copsub::SubtitleController ctrl(cfg, std::move(b));

    // Active FE subtitle stays intact when an inaudible immediate line arrives
    ctrl.submit_delayed("[Dispatch] Audible.", 0, 1000, copsub::kRouteFe);
    CHECK(st.shown.size() == 1);
    CHECK(ctrl.active_handle() == 1);

    audible_fe = false;
    ctrl.submit_delayed("[Dispatch] Inaudible immédiat.", 0, 1200, copsub::kRouteFe);
    CHECK(st.shown.size() == 1);
    CHECK(st.cleared.empty());
    CHECK(ctrl.active_handle() == 1);

    // Delayed line suppressed when route becomes inaudible before show_at_ms
    ctrl.submit_delayed("[Dispatch] Retardé muet.", 1000, 1500, copsub::kRouteFe);
    CHECK(ctrl.scheduled_count() == 1);
    ctrl.tick(2500);
    CHECK(st.shown.size() == 1);
    CHECK(ctrl.scheduled_count() == 0);

    // Delayed line displayed when route is audible at show_at_ms
    ctrl.submit_delayed("[Hélico] Retardé audible.", 1000, 3000, copsub::kRoutePos);
    audible_pos = true;
    ctrl.tick(4000);
    CHECK(st.shown.size() == 2);
    CHECK(st.shown[1] == "[Hélico] Retardé audible.");

    // Deferred pending line dropped if it becomes inaudible while official dialogue was busy
    st.conversation_playing = true;
    st.subtitle_count = 1;
    audible_fe = true;
    ctrl.submit_delayed("[Dispatch] En attente.", 0, 5000, copsub::kRouteFe);
    CHECK(st.shown.size() == 2);

    audible_fe = false;
    st.conversation_playing = false;
    st.subtitle_count = 0;
    ctrl.tick(5500);
    CHECK(st.shown.size() == 2);
}

void test_subtitle_controller_expiry_and_replace() {
    copsub::ModConfig cfg;
    FakeBackendState st;
    copsub::SubtitleController ctrl(cfg, make_fake_backend(st));

    ctrl.submit("[Dispatch] Ligne 1", 1000);
    CHECK(ctrl.active_handle() == 1);
    st.subtitle_count = 1;  // only our own subtitle

    // Submitting a second line while only ours is showing replaces it cleanly
    ctrl.submit("[Dispatch] Ligne 2", 1500);
    CHECK(st.cleared.size() == 1);
    CHECK(st.cleared[0] == 1);
    CHECK(st.shown.size() == 2);
    CHECK(ctrl.active_handle() == 2);

    // After duration elapses, handle expires
    ctrl.tick(1500 + static_cast<uint64_t>(st.durations[1]) + 10);
    CHECK(ctrl.active_handle() == 0);
}

}  // namespace

int main() {
    run_test("sanitizer_accents_and_controls", test_sanitizer_accents_and_controls);
    run_test("sanitizer_utf8_boundary_truncation", test_sanitizer_utf8_boundary_truncation);
    run_test("config_parsing_and_clamping", test_config_parsing_and_clamping);
    run_test("dictionary_lookup_and_roles", test_dictionary_lookup_and_roles);
    run_test("dictionary_v2_exact_slots_templates", test_dictionary_v2_exact_slots_templates);
    run_test("dictionary_v2_desc_slots", test_dictionary_v2_desc_slots);
    run_test("dictionary_v2_adjacent_slots_and_prepositions", test_dictionary_v2_adjacent_slots_and_prepositions);
    run_test("dictionary_v2_strict_slots_and_locations", test_dictionary_v2_strict_slots_and_locations);
    run_test("dictionary_v2_passthrough_and_multilang", test_dictionary_v2_passthrough_and_multilang);
    run_test("dictionary_unicode_and_malformed", test_dictionary_unicode_and_malformed);
    run_test("subtitle_controller_normal_and_cancel", test_subtitle_controller_normal_and_cancel);
    run_test("subtitle_controller_official_priority_and_defer", test_subtitle_controller_official_priority_and_defer);
    run_test("subtitle_controller_delayed_scheduling", test_subtitle_controller_delayed_scheduling);
    run_test("subtitle_controller_audibility_filter", test_subtitle_controller_audibility_filter);
    run_test("subtitle_controller_expiry_and_replace", test_subtitle_controller_expiry_and_replace);

    std::cout << "\nSummary: " << (g_tests_run - g_tests_failed) << " passed, " << g_tests_failed << " failed (" << g_tests_run << " tests)\n";
    return g_tests_failed == 0 ? 0 : 1;
}
