/** @file rules_integration_test.cpp
 *  @brief Cross-subsystem checks for the active-face / capabilities plan (slice S3): the rules capability bitmask on
 *         ServerInfo_Game, Command_QueryCardSupport, the parsed-spec cache on CardFace, and a game where several
 *         rules subsystems (active face, enters-tapped replacement, offered triggers, support verdicts) meet.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abstract_participant.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_game.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"spark", "Name:Test Spark\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 3\n"},
    {"vanilla", "Name:Test Vanilla\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"mixed", "Name:Test Mixed\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBOdd\n"
              "SVar:DBOdd:DB$ Frobnicate | Amount$ 1\n"
              "A:AB$ GainLife | Cost$ T | LifeAmount$ 1\n"},
    {"hopeless", "Name:Test Hopeless\nManaCost:2\nTypes:Artifact\nA:AB$ Frobnicate | Cost$ T\n"},
    {"vetoed", "Name:Test Vetoed\nManaCost:2\nTypes:Enchantment\nA:SP$ GainLife | LifeAmount$ 1\n"
               "S:Mode$ Frobnicate | Affected$ Creature\n"},
    {"fireice", "Name:Test Fire\nManaCost:1 R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 3\n"
                "AlternateMode:Split\n\nALTERNATE\n\nName:Test Ice\nManaCost:1 U\nTypes:Instant\n"
                "A:SP$ Frobnicate | Amount$ 1\n"},
    {"tapchime", "Name:Test Tapchime\nTypes:Land\n"
                 "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
                 "ReplaceWith$ ETBTapped | Description$ CARDNAME enters tapped.\n"
                 "SVar:ETBTapped:DB$ Tap | Defined$ Self | ETB$ True\n"
                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                 "Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"evendo", "Name:Test Evendo\nManaCost:no cost\nTypes:Land Planet\n"
               "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
               "ReplaceWith$ ETBTapped | Description$ This land enters tapped.\n"
               "SVar:ETBTapped:DB$ Tap | Defined$ Self | ETB$ True\n"
               "A:AB$ Mana | Cost$ T | Produced$ G | SpellDescription$ Add {G}.\n"
               "K:Station\n"
               "S:Mode$ Continuous | AffectedDefined$ Self | Station$ 12 | AddAbility$ EvendoMana | "
               "Description$ STATION 12+\n"
               "SVar:EvendoMana:AB$ Mana | Cost$ G T | Produced$ G | Amount$ X\n"
               "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int copies = 0; copies < 4; ++copies) {
        deck.addCard("Test Tapchime", "main");
        deck.addCard("Test Evendo", "main");
        deck.addCard("Test Fire // Test Ice", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RulesIntegrationTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Asks as @p asker through processGameCommand, the way a client does. Checks no events are queued.
    Response::ResponseCode query(const QString &card,
                                 const QString &face,
                                 Response_CardSupport &out,
                                 Server_AbstractParticipant *asker = nullptr)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_QueryCardSupport::ext);
        cmd->set_card_name(card.toStdString());
        if (!face.isEmpty()) {
            cmd->set_face_name(face.toStdString());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto code = (asker ? asker : players[0])->processGameCommand(command, rc, ges);
        if (code == Response::RespOk) {
            const auto *re = dynamic_cast<const Response_CardSupport *>(rc.getResponseExtension());
            EXPECT_NE(re, nullptr);
            if (re) {
                out = *re;
            }
        }
        EXPECT_TRUE(ges.getGameEventList().isEmpty()) << "a support query must not queue game events";
        return code;
    }

    static bool hasReason(const Response_CardSupport &r, const char *reason)
    {
        for (const auto &s : r.reasons()) {
            if (s == reason) {
                return true;
            }
        }
        return false;
    }
};

} // namespace

TEST_F(RulesIntegrationTest, GameInfoAdvertisesCapabilitiesWhenScriptsAreLoaded)
{
    startGame();
    ServerInfo_Game info;
    game->getInfo(info);
    ASSERT_TRUE(info.has_rules_capabilities());
    const quint64 mask = info.rules_capabilities();
    using namespace serverrules;
    for (RulesCapability bit :
         {CapForgeScriptsLoaded, CapActiveFace, CapValidTargets, CapPromptProtocol, CapCombatModel, CapStackOrder,
          CapCardSupportQuery, CapCreatureDamage, CapNamedCounters, CapManaCosts}) {
        EXPECT_TRUE(mask & capabilityBit(bit)) << "bit " << bit;
    }
    // Priority passing has not merged here must not claim their bits.
    for (RulesCapability bit : {CapPriorityPassing}) {
        EXPECT_FALSE(mask & capabilityBit(bit)) << "bit " << bit;
    }
}

TEST_F(RulesIntegrationTest, CapabilitiesShrinkWithoutScriptsOrAutomation)
{
    using namespace serverrules;
    const quint64 plain = rulesCapabilities(nullptr, true);
    EXPECT_FALSE(plain & capabilityBit(CapForgeScriptsLoaded));
    EXPECT_FALSE(plain & capabilityBit(CapCardSupportQuery));
    EXPECT_FALSE(plain & capabilityBit(CapValidTargets));
    EXPECT_TRUE(plain & capabilityBit(CapActiveFace));

    rules::CardScriptLibrary empty;
    EXPECT_FALSE(rulesCapabilities(&empty, true) & capabilityBit(CapForgeScriptsLoaded));

    const quint64 manual = rulesCapabilities(&server.library, false);
    EXPECT_TRUE(manual & capabilityBit(CapForgeScriptsLoaded));
    EXPECT_TRUE(manual & capabilityBit(CapCardSupportQuery));
    EXPECT_FALSE(manual & capabilityBit(CapValidTargets));
    EXPECT_FALSE(manual & capabilityBit(CapPromptProtocol));

    startGame(false);
    ServerInfo_Game info;
    game->getInfo(info);
    EXPECT_EQ(info.rules_capabilities(), manual);
}

TEST_F(RulesIntegrationTest, SupportQueryGivesAutomatedPartialManualAndNoScript)
{
    startGame();
    Response_CardSupport r;
    ASSERT_EQ(query("Test Spark", "", r), Response::RespOk);
    EXPECT_EQ(r.status(), Response_CardSupport::AUTOMATED);
    EXPECT_EQ(r.reasons_size(), 0);
    ASSERT_EQ(r.face_names_size(), 1);
    EXPECT_EQ(r.face_names(0), "Test Spark");
    EXPECT_FALSE(r.summary().empty());

    ASSERT_EQ(query("Test Vanilla", "", r), Response::RespOk);
    EXPECT_EQ(r.status(), Response_CardSupport::AUTOMATED);

    ASSERT_EQ(query("Test Mixed", "", r), Response::RespOk);
    EXPECT_EQ(r.status(), Response_CardSupport::PARTIAL);
    EXPECT_GT(r.reasons_size(), 0);
    EXPECT_NE(r.summary().find("of"), std::string::npos);

    ASSERT_EQ(query("Test Hopeless", "", r), Response::RespOk);
    EXPECT_EQ(r.status(), Response_CardSupport::MANUAL);
    EXPECT_GT(r.reasons_size(), 0);

    ASSERT_EQ(query("Test Vetoed", "", r), Response::RespOk);
    EXPECT_EQ(r.status(), Response_CardSupport::MANUAL);
    EXPECT_GT(r.reasons_size(), 0);

    ASSERT_EQ(query("No Such Card", "", r), Response::RespOk);
    EXPECT_EQ(r.status(), Response_CardSupport::NO_SCRIPT);
    EXPECT_EQ(r.face_names_size(), 0);
}

TEST_F(RulesIntegrationTest, SupportQueryReportsEachFaceOfASplitCard)
{
    startGame();
    Response_CardSupport r;
    ASSERT_EQ(query("Test Fire // Test Ice", "Test Fire", r), Response::RespOk);
    EXPECT_EQ(r.status(), Response_CardSupport::AUTOMATED);
    ASSERT_EQ(r.face_names_size(), 1);
    EXPECT_EQ(r.face_names(0), "Test Fire");

    ASSERT_EQ(query("Test Fire // Test Ice", "Test Ice", r), Response::RespOk);
    EXPECT_NE(r.status(), Response_CardSupport::AUTOMATED);

    // A face name works as the card name too.
    ASSERT_EQ(query("Test Fire", "", r), Response::RespOk);
    EXPECT_EQ(r.status(), Response_CardSupport::AUTOMATED);
    EXPECT_EQ(r.face_names_size(), 1);

    // No face: the least automated half decides, both are listed.
    ASSERT_EQ(query("Test Fire // Test Ice", "", r), Response::RespOk);
    EXPECT_NE(r.status(), Response_CardSupport::AUTOMATED);
    EXPECT_EQ(r.face_names_size(), 2);
}

TEST_F(RulesIntegrationTest, SupportQueryRejectsBadInput)
{
    startGame();
    Response_CardSupport r;
    EXPECT_EQ(query("", "", r), Response::RespInvalidData);
    EXPECT_EQ(query(QString(5000, 'x'), "", r), Response::RespInvalidData);
    EXPECT_EQ(query("Test Fire // Test Ice", "Test Nothing", r), Response::RespNameNotFound);
}

TEST_F(RulesIntegrationTest, SupportQueryAnswersWithoutALibrary)
{
    startGame();
    server.hasLibrary = false;
    Response_CardSupport r;
    ASSERT_EQ(query("Test Spark", "", r), Response::RespOk);
    EXPECT_EQ(r.status(), Response_CardSupport::NO_SCRIPT);
    ServerInfo_Game info;
    game->getInfo(info);
    EXPECT_FALSE(info.rules_capabilities() & serverrules::capabilityBit(serverrules::CapCardSupportQuery));
}

TEST_F(RulesIntegrationTest, ParsedSpecsAreBuiltOnceAndMatchTheParser)
{
    const auto lookup = server.library.find("Test Tapchime");
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces[0];
    ASSERT_EQ(face.triggers.size(), 1);
    ASSERT_EQ(face.replacements.size(), 1);

    const std::shared_ptr<const rules::ParsedSpecs> specs = rules::parsedSpecs(face);
    EXPECT_EQ(specs, rules::parsedSpecs(face)) << "second call must reuse the cache";
    const rules::ParsedSpecs &first = *specs;
    ASSERT_EQ(first.triggers.size(), 1);
    ASSERT_EQ(first.replacements.size(), 1);

    const rules::TriggerSpec fresh = rules::TriggerSpec::parse(face.triggers[0]);
    EXPECT_EQ(first.triggers[0].event, fresh.event);
    EXPECT_EQ(first.triggers[0].selfOnly, fresh.selfOnly);
    EXPECT_EQ(first.triggers[0].unsupported, fresh.unsupported);
    EXPECT_EQ(first.replacements[0].kind, rules::ReplacementSpec::parse(face, face.replacements[0]).kind);
    EXPECT_EQ(rules::cachedReplacementSpec(face, face.replacements[0]).kind, first.replacements[0].kind);
    EXPECT_TRUE(rules::cachedTriggerSpec(face, face.triggers[0]).matches(rules::TriggerSpec::Event::Entered));

    // A copy carries no cache, so editing it cannot serve the original's specs.
    rules::CardFace copy = face;
    copy.triggers.clear();
    EXPECT_TRUE(rules::parsedSpecs(copy)->triggers.isEmpty());
    EXPECT_EQ(rules::parsedSpecs(face)->triggers.size(), 1);
    // A line that is not on the face is parsed directly.
    const rules::ScriptAbility stray = face.triggers[0];
    EXPECT_EQ(rules::cachedTriggerSpec(face, stray).event, fresh.event);
}

/// Active face, enters-tapped replacement, offered triggers and the support verdict in one game.
TEST_F(RulesIntegrationTest, SubsystemsAgreeInOneGame)
{
    startGame();
    Server_Player *me = players[0];

    // Enters-tapped replacement then the ETB offer, both served from the cached specs.
    Server_Card *land = nullptr;
    for (Server_Card *card : zone(me, ZoneNames::DECK)->getCards()) {
        if (card->getName() == "Test Tapchime") {
            land = card;
            break;
        }
    }
    ASSERT_NE(land, nullptr);
    GameCommand moveCommand;
    auto *mc = moveCommand.MutableExtension(Command_MoveCard::ext);
    mc->set_start_player_id(me->getPlayerId());
    mc->set_start_zone(ZoneNames::DECK);
    mc->mutable_cards_to_move()->add_card()->set_card_id(zone(me, ZoneNames::DECK)->getCards().indexOf(land));
    mc->set_target_player_id(me->getPlayerId());
    mc->set_target_zone(ZoneNames::TABLE);
    mc->set_x(0);
    mc->set_y(0);
    GameEventStorage ges;
    ResponseContainer moveRc(0);
    ASSERT_EQ(me->processGameCommand(moveCommand, moveRc, ges), Response::RespOk);
    Server_Card *onTable = zone(me, ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(onTable->getName(), "Test Tapchime");
    EXPECT_TRUE(onTable->getTapped());
    int offers = 0;
    for (Server_Card *card : zone(me, ZoneNames::STACK)->getCards()) {
        offers += card->isOfferedTrigger() ? 1 : 0;
    }
    EXPECT_EQ(offers, 1);

    // The card's support verdict says the same things the resolver relied on.
    Response_CardSupport r;
    ASSERT_EQ(query("Test Tapchime", "", r, me), Response::RespOk);
    EXPECT_EQ(r.status(), Response_CardSupport::AUTOMATED);

    // A spectator-less second player gets the same answer, and the query never changed the board.
    ASSERT_EQ(query("Test Tapchime", "", r, players[1]), Response::RespOk);
    EXPECT_EQ(r.status(), Response_CardSupport::AUTOMATED);
    EXPECT_TRUE(onTable->getTapped());
}

TEST_F(RulesIntegrationTest, EvendoStyleCardEntersTappedTapsForManaAndReportsAutomated)
{
    startGame();
    Server_Player *me = players[0];

    Server_Card *land = nullptr;
    for (Server_Card *card : zone(me, ZoneNames::DECK)->getCards()) {
        if (card->getName() == "Test Evendo") {
            land = card;
            break;
        }
    }
    ASSERT_NE(land, nullptr);

    GameCommand moveCommand;
    auto *mc = moveCommand.MutableExtension(Command_MoveCard::ext);
    mc->set_start_player_id(me->getPlayerId());
    mc->set_start_zone(ZoneNames::DECK);
    mc->mutable_cards_to_move()->add_card()->set_card_id(zone(me, ZoneNames::DECK)->getCards().indexOf(land));
    mc->set_target_player_id(me->getPlayerId());
    mc->set_target_zone(ZoneNames::TABLE);
    mc->set_x(0);
    mc->set_y(0);
    GameEventStorage ges;
    ResponseContainer moveRc(0);
    ASSERT_EQ(me->processGameCommand(moveCommand, moveRc, ges), Response::RespOk);

    Server_Card *onTable = zone(me, ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(onTable->getName(), "Test Evendo");
    EXPECT_TRUE(onTable->getTapped());

    // Untap by hand and tap for {G}.
    GameCommand untapCommand;
    auto *attr = untapCommand.MutableExtension(Command_SetCardAttr::ext);
    attr->set_zone(ZoneNames::TABLE);
    attr->set_card_id(onTable->getId());
    attr->set_attribute(AttrTapped);
    attr->set_attr_value("0");
    GameEventStorage untapGes;
    ResponseContainer untapRc(0);
    ASSERT_EQ(me->processGameCommand(untapCommand, untapRc, untapGes), Response::RespOk);
    ASSERT_FALSE(onTable->getTapped());

    GameCommand tapCommand;
    auto *tm = tapCommand.MutableExtension(Command_TapForMana::ext);
    tm->set_card_id(onTable->getId());
    tm->set_ability_index(0);
    GameEventStorage tapGes;
    ResponseContainer tapRc(0);
    ASSERT_EQ(me->processGameCommand(tapCommand, tapRc, tapGes), Response::RespOk);
    EXPECT_TRUE(onTable->getTapped());
    int green = 0;
    for (const Server_Counter *c : me->getCounters()) {
        if (c->getName() == QLatin1String("g")) {
            green = c->getCount();
        }
    }
    EXPECT_EQ(green, 1);

    Response_CardSupport r;
    ASSERT_EQ(query("Test Evendo", "", r, me), Response::RespOk);
    EXPECT_EQ(r.status(), Response_CardSupport::AUTOMATED) << r.summary();

    // The verdict is only honest if the server holds the 12+ ability back until the 12th charge counter.
    const auto granted = [&] { return grantedManaOf(game, server.library, onTable); };
    EXPECT_TRUE(granted().lines.isEmpty());
    ASSERT_TRUE(onTable->setCounterByType(QStringLiteral("charge"), 11));
    EXPECT_TRUE(granted().lines.isEmpty());
    ASSERT_TRUE(onTable->setCounterByType(QStringLiteral("charge"), 12));
    EXPECT_EQ(granted().lines.size(), 1);
    EXPECT_FALSE(granted().unknown);
}

TEST_F(RulesIntegrationTest, RealEvendoWakingHavenEntersTappedAndReportsAutomated)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile f(folder + "/e/evendo_waking_haven.txt");
    if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    QString text = QString::fromUtf8(f.readAll());
    text.replace("Name:Evendo, Waking Haven", "Name:Test Evendo");
    server.library.addScript("e/evendo_waking_haven.txt", text);

    startGame();
    Server_Player *me = players[0];

    Response_CardSupport r;
    ASSERT_EQ(query("Test Evendo", "", r, me), Response::RespOk);
    EXPECT_EQ(r.status(), Response_CardSupport::AUTOMATED) << r.summary();

    Server_Card *land = nullptr;
    for (Server_Card *card : zone(me, ZoneNames::DECK)->getCards()) {
        if (card->getName() == "Test Evendo") {
            land = card;
            break;
        }
    }
    ASSERT_NE(land, nullptr);
    GameCommand moveCommand;
    auto *mc = moveCommand.MutableExtension(Command_MoveCard::ext);
    mc->set_start_player_id(me->getPlayerId());
    mc->set_start_zone(ZoneNames::DECK);
    mc->mutable_cards_to_move()->add_card()->set_card_id(zone(me, ZoneNames::DECK)->getCards().indexOf(land));
    mc->set_target_player_id(me->getPlayerId());
    mc->set_target_zone(ZoneNames::TABLE);
    mc->set_x(0);
    mc->set_y(0);
    GameEventStorage ges;
    ResponseContainer moveRc(0);
    ASSERT_EQ(me->processGameCommand(moveCommand, moveRc, ges), Response::RespOk);
    Server_Card *onTable = zone(me, ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(onTable->getName(), "Test Evendo");
    EXPECT_TRUE(onTable->getTapped());
}
