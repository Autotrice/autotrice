/** @file train_t8_441_last_known_copies_test.cpp
 *  @brief Leftovers around last-known copies: a populate that pumps Haste and leaves the token at the next end step
 *         is automated (the Haste is a buff on the token, not a copy exception), while any other populate pump or
 *         exception stays manual. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    // Determined Iteration's shape: populate, pump Haste, sacrifice at the next end step.
    {"hurried", "Name:Test Hurried Populator\nManaCost:1 G\nTypes:Sorcery\nA:SP$ CopyPermanent | Populate$ True | "
                "PumpKeywords$ Haste | AtEOT$ Sacrifice\n"},
    // The same pump with no end-step duty: the token would keep the Haste past the turn, still manual.
    {"unhurried", "Name:Test Unhurried Populator\nManaCost:1 G\nTypes:Sorcery\nA:SP$ CopyPermanent | Populate$ True | "
                  "PumpKeywords$ Haste\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Decaying Soil: a Threshold static granting a dies trigger and the ability it executes. That ability names the
    // event card in its new zone (TriggeredNewCardLKICopy), which only the trigger's scope carries.
    {"soil", "Name:Test Soil\nManaCost:1 B\nTypes:Enchantment\n"
             "S:Mode$ Continuous | AffectedDefined$ Self | AddTrigger$ TrigDies | AddAbility$ TrigReturn | "
             "Condition$ Threshold\n"
             "SVar:TrigDies:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
             "Creature.!token+YouOwn | Execute$ TrigReturn | TriggerZones$ Battlefield\n"
             "SVar:TrigReturn:AB$ ChangeZone | Cost$ 1 | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | "
             "Destination$ Hand\n"},
};

const char *kTokens[][2] = {
    {"g_1_1_test_saproling",
     "Name:Test Saproling Token\nManaCost:no cost\nColors:green\nTypes:Creature Saproling\nPT:1/1\nOracle:\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Hurried Populator", "main");
    deck.addCard("Test Hurried Populator", "main");
    deck.addCard("Test Unhurried Populator", "main");
    deck.addCard("Test Unhurried Populator", "main");
    deck.addCard("Test Soil", "main");
    deck.addCard("Test Soil", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LastKnownCopiesTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &token : kTokens) {
            server.library.addTokenScript(token[0], token[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A token from the test token script @p key.
    Server_Card *token(Server_Player *player, const QString &name, const QString &key, const QString &pt = "1/1")
    {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        GameEventStorage ges;
        Server_Card *card = player->createTokenCard(table, {name, QString()}, table->getCards().size(), 0, QString(),
                                                    true, ges, false, "g", pt);
        if (!key.isEmpty()) {
            card->setTokenScript(key);
        }
        return card;
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(LastKnownCopiesTest, PopulateHasteAtEndStepIsNotACopyException)
{
    using rules::ScriptAbility;
    const auto reasons = [](const QString &line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    // Determined Iteration: populate, Haste, sacrifice at the next end step.
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Populate$ True | PumpKeywords$ Haste | AtEOT$ Sacrifice").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Populate$ True | PumpKeywords$ Haste | AtEOT$ Exile").isEmpty());
    // No end-step duty: the Haste outlives the buff, so it stays a copy exception.
    EXPECT_FALSE(reasons("SP$ CopyPermanent | Populate$ True | PumpKeywords$ Haste").isEmpty());
    // Any other pump keyword is still a copy exception.
    EXPECT_FALSE(reasons("SP$ CopyPermanent | Populate$ True | PumpKeywords$ Flying | AtEOT$ Sacrifice").isEmpty());
    EXPECT_FALSE(
        reasons("SP$ CopyPermanent | Populate$ True | PumpKeywords$ Haste & Flying | AtEOT$ Sacrifice").isEmpty());
    // And so is a real exception next to Haste.
    EXPECT_FALSE(reasons("SP$ CopyPermanent | Populate$ True | AddKeywords$ Haste | AtEOT$ Sacrifice").isEmpty());
}

TEST_F(LastKnownCopiesTest, AGrantedTriggersExecuteIsJudgedAsTheTriggerNotAnActivatedAbility)
{
    // Decaying Soil: the Continuous grant adds the dies trigger and the ability it executes. The ability names the
    // event card in its new zone (TriggeredNewCardLKICopy), which only the trigger's scope carries.
    const auto grantOf = [](const char *addAbility) {
        const QString text =
            QStringLiteral("Name:Test Soil\nManaCost:1 B\nTypes:Enchantment\n"
                           "S:Mode$ Continuous | AffectedDefined$ Self | AddTrigger$ TrigDies | AddAbility$ ") +
            QString::fromLatin1(addAbility) +
            QStringLiteral(" | Condition$ Threshold\n"
                           "SVar:TrigDies:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                           "ValidCard$ Creature.!token+YouOwn | Execute$ TrigReturn | TriggerZones$ Battlefield\n"
                           "SVar:TrigReturn:AB$ ChangeZone | Cost$ 1 | Defined$ TriggeredNewCardLKICopy | Origin$ "
                           "Graveyard | Destination$ Hand\n"
                           "SVar:TrigDraw:AB$ Draw | NumCards$ 1\n");
        const rules::CardFace face = rules::CardScript::parse(text).faces[0];
        return rules::AbilityGrant::parse(face.statics.value(0), face);
    };
    const rules::AbilityGrant soil = grantOf("TrigReturn");
    EXPECT_TRUE(soil.unsupported.isEmpty()) << soil.unsupported.join(',').toStdString();
    EXPECT_TRUE(soil.triggers.contains(QStringLiteral("TrigDies")));
    EXPECT_FALSE(soil.abilities.contains(QStringLiteral("TrigReturn")));
    EXPECT_TRUE(soil.runs);
    // A name no co-granted trigger executes is still read as an activated ability.
    const rules::AbilityGrant mixed = grantOf("TrigReturn & TrigDraw");
    EXPECT_TRUE(mixed.unsupported.isEmpty()) << mixed.unsupported.join(',').toStdString();
    EXPECT_FALSE(mixed.abilities.contains(QStringLiteral("TrigReturn")));
    EXPECT_TRUE(mixed.abilities.contains(QStringLiteral("TrigDraw")));
}

TEST_F(LastKnownCopiesTest, TheGrantedDiesTriggerIsOfferedAndTheAbilityItExecutesIsNot)
{
    startGame();
    Server_Card *soil = put(players[0], "Test Soil", ZoneNames::TABLE);
    ASSERT_NE(soil, nullptr);
    for (int i = 0; i < 7; ++i) { // Threshold: seven or more cards in the graveyard
        ASSERT_NE(put(players[0], "Test Bear", ZoneNames::GRAVE), nullptr);
    }
    const GrantedTriggerSet triggers = grantedTriggersOf(game, server.library, soil);
    ASSERT_EQ(triggers.lines.size(), 1);
    EXPECT_EQ(triggers.lines[0].svars, QStringList({QStringLiteral("TrigDies")}));
    // TrigReturn is the trigger's Execute$: run by the trigger, never offered as an activated ability.
    EXPECT_TRUE(grantedAbilitiesOf(game, server.library, soil).isEmpty());
}

TEST_F(LastKnownCopiesTest, BelowThresholdTheDiesGrantIsOff)
{
    startGame();
    Server_Card *soil = put(players[0], "Test Soil", ZoneNames::TABLE);
    ASSERT_NE(soil, nullptr);
    for (int i = 0; i < 6; ++i) {
        ASSERT_NE(put(players[0], "Test Bear", ZoneNames::GRAVE), nullptr);
    }
    EXPECT_TRUE(grantedTriggersOf(game, server.library, soil).lines.isEmpty());
}

TEST_F(LastKnownCopiesTest, HurriedPopulateMakesAHasteTokenAndSacrificesItAtTheEndStep)
{
    startGame();
    token(players[0], "Test Saproling Token", "g_1_1_test_saproling");
    Server_Card *spell = put(players[0], "Test Hurried Populator", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 2);
    Server_Card *made = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    EXPECT_TRUE(combatKeywordsOf(server.library, made).contains(QStringLiteral("Haste")));
    EXPECT_EQ(game->getEndStepDuties().size(), 1);
    game->setActivePhase(10);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 1);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(LastKnownCopiesTest, UndoTakesTheHasteTokenAndItsEndStepDutyBack)
{
    startGame();
    token(players[0], "Test Saproling Token", "g_1_1_test_saproling");
    Server_Card *spell = put(players[0], "Test Hurried Populator", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 1);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(LastKnownCopiesTest, PopulateHasteWithoutAnEndStepDutyStaysManual)
{
    startGame();
    token(players[0], "Test Saproling Token", "g_1_1_test_saproling");
    Server_Card *spell = put(players[0], "Test Unhurried Populator", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 1);
}

} // namespace
