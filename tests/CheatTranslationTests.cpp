#include "TestHarness.hpp"

#include "retroblast/adapters/NesAdapter.hpp"
#include "retroblast/storage/CheatStore.hpp"

#include <filesystem>

namespace {

using namespace retroblast::adapters;
using namespace retroblast::storage;

void testGameGenieValidationAndAlphabet() {
    NesAdapter nes;

    const auto& spec = nes.cheatKeyboardSpec();
    RB_REQUIRE(spec.uppercaseOnly, "NES Game Genie keyboard must be uppercase-only");
    RB_REQUIRE(spec.allowedCharacters == "APZLGITYEOXUKSVN", "NES Game Genie alphabet must match APZLGITYEOXUKSVN");

    // Valid 6- and 8-character codes (including lowercase normalization & whitespace trimming).
    const auto v1 = nes.validateCheatCode("  oztllx ");
    RB_REQUIRE(v1.valid && v1.normalizedCode == "OZTLLX", "Lowercase 6-char code normalizes to uppercase");

    const auto v2 = nes.validateCheatCode("SXIOPO");
    RB_REQUIRE(v2.valid && v2.normalizedCode == "SXIOPO", "Valid 6-char Game Genie code accepted");

    const auto v8 = nes.validateCheatCode("APZLGITY");
    RB_REQUIRE(v8.valid && v8.normalizedCode == "APZLGITY", "Valid 8-char Game Genie code accepted");
    const auto decoded8 = NesAdapter::decodeGameGenie("APZLGITY");
    RB_REQUIRE(decoded8.has_value() && decoded8->compare.has_value(), "8-char Game Genie decodes compare byte");

    // Invalid characters outside APZLGITYEOXUKSVN must fail with clear error.
    const auto badChar = nes.validateCheatCode("BZTLLX");
    RB_REQUIRE(!badChar.valid && !badChar.errorMessage.empty(), "Invalid letter 'B' must be rejected");

    // Invalid lengths (5, 7, 9) must fail.
    RB_REQUIRE(!nes.validateCheatCode("OZTLL").valid, "5-char code rejected");
    RB_REQUIRE(!nes.validateCheatCode("OZTLLXA").valid, "7-char code rejected");
    RB_REQUIRE(!nes.validateCheatCode("APZLGITYE").valid, "9-char code rejected");
}

void testRegressionKeepPowerUpsWhenHitGroupedCheat() {
    NesAdapter nes;

    // Proposal Page 5 Regression Case: Keep power-ups when hit (NES) = OZTLLX + AATLGZ + SZLIVO
    CheatGroup keepPowerUps;
    keepPowerUps.id = "smb_keep_powerups";
    keepPowerUps.name = "Keep power-ups when hit";
    keepPowerUps.enabled = true;
    keepPowerUps.format = CheatFormat::NesGameGenie;
    keepPowerUps.codes = { "OZTLLX", "AATLGZ", "SZLIVO" };

    CheatGroup infiniteLives;
    infiniteLives.id = "smb_inf_lives";
    infiniteLives.name = "Infinite lives";
    infiniteLives.enabled = false;
    infiniteLives.format = CheatFormat::NesGameGenie;
    infiniteLives.codes = { "SXIOPO" };

    std::vector<std::string> errors;
    const auto commands = nes.translateCheatGroups({ keepPowerUps, infiniteLives }, &errors);
    RB_REQUIRE(errors.empty(), "Valid grouped cheats must produce zero errors");
    RB_REQUIRE(commands.size() == 1, "Only enabled group translates to a core command");
    RB_REQUIRE(commands[0].groupId == "smb_keep_powerups", "Command references enabled group");
    RB_REQUIRE(commands[0].coreCode == "OZTLLX+AATLGZ+SZLIVO", "Grouped codes translate into '+'-joined FCEUmm payload");

    // Disabling the toggle yields zero active commands.
    keepPowerUps.enabled = false;
    const auto disabledCommands = nes.translateCheatGroups({ keepPowerUps, infiniteLives }, &errors);
    RB_REQUIRE(disabledCommands.empty(), "Disabling the single toggle disables all three codes together");

    // Invalid code inside a group must surface an error and never be silently ignored.
    CheatGroup broken;
    broken.id = "bad";
    broken.name = "Broken cheat";
    broken.enabled = true;
    broken.format = CheatFormat::NesGameGenie;
    broken.codes = { "OZTLLX", "INVALID!" };
    const auto brokenCmds = nes.translateCheatGroups({ broken }, &errors);
    RB_REQUIRE(brokenCmds.empty(), "Broken group must not be sent to core");
    RB_REQUIRE(!errors.empty(), "Broken group must report explicit error");
}

void testChtImportAndCheatStorePersistence() {
    NesAdapter nes;
    const char* sampleCht = R"(
cheats = 2
cheat0_desc = "Keep power-ups when hit"
cheat0_code = "OZTLLX+AATLGZ+SZLIVO"
cheat0_enable = true
cheat1_desc = "Unsupported raw"
cheat1_code = "00FF:99"
cheat1_enable = true
)";

    std::vector<std::string> warnings;
    const auto parsed = nes.parseChtContent(sampleCht, &warnings);
    RB_REQUIRE(parsed.size() == 1, "Only valid Game Genie .cht entry imported");
    RB_REQUIRE(parsed[0].name == "Keep power-ups when hit", "Cheat description preserved");
    RB_REQUIRE(parsed[0].codes.size() == 3 && parsed[0].codes[0] == "OZTLLX" &&
        parsed[0].codes[1] == "AATLGZ" && parsed[0].codes[2] == "SZLIVO",
        "All three grouped codes imported");
    RB_REQUIRE(warnings.size() == 1, "Unsupported entry emits warning instead of silent ignore");

    const auto tmpRoot = std::filesystem::temp_directory_path() / "retroblast_cheat_test";
    std::filesystem::remove_all(tmpRoot);
    auto layout = StorageLayout::fromSingleRoot(tmpRoot);
    RB_REQUIRE(layout.ensureDirectories(), "Ensure temp dirs");

    CheatStore store(layout);
    RB_REQUIRE(store.saveGameCheats(ConsoleId::Nes, "smb1_hash", parsed), "Save game cheats");
    const auto reloaded = store.loadGameCheats(ConsoleId::Nes, "smb1_hash");
    RB_REQUIRE(reloaded.size() == 1, "Reloaded cheat group count matches");
    RB_REQUIRE(reloaded[0].name == "Keep power-ups when hit" && reloaded[0].enabled, "Reloaded metadata matches");
    RB_REQUIRE(reloaded[0].codes == parsed[0].codes, "Reloaded grouped codes match exactly");

    std::filesystem::remove_all(tmpRoot);
}

void runAll() {
    testGameGenieValidationAndAlphabet();
    testRegressionKeepPowerUpsWhenHitGroupedCheat();
    testChtImportAndCheatStorePersistence();
}

} // namespace

int main() {
    return retroblast::test::runTestSuite("CheatTranslationTests", &runAll);
}
