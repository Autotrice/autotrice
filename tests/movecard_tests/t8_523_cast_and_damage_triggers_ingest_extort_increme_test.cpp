/** @file t8_523_cast_and_damage_triggers_ingest_extort_increme_test.cpp
 *  @brief t8-523 Ingest / Extort / Increment: `K:Ingest` exiles the damaged player's top card after combat damage,
 *         `K:Increment` counters the source when a spell cost more than its power, and `K:Extort` stays manual
 *         because the gain-life amount Forge writes has no server reader. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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

// Made-up cards in Forge syntax: the keyword line is exactly what the slice expands. `Test Bolt` costs two mana
// and `Test Cheap` one, so a cast of each says what the Increment gate sees.
const char *kScripts[][2] = {
    {"ingestor", "Name:Test Ingestor\nManaCost:1 U\nTypes:Creature Eldrazi Drone\nPT:2/2\nK:Ingest\n"},
    {"incrementer", "Name:Test Incrementer\nManaCost:1 W\nTypes:Creature Human Cleric\nPT:1/1\nK:Increment\n"},
    {"extorter", "Name:Test Extorter\nManaCost:1 W/B\nTypes:Creature Human Cleric\nPT:1/2\nK:Extort\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:2\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"cheap", "Name:Test Cheap\nManaCost:1\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Ingestor", "Test Incrementer", "Test Extorter", "Test Bear", "Test Bolt",
                             "Test Cheap"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CastAndDamageKeywordsTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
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
                          .maxPlayers = 3,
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
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0),
                      Response::RespOk);
            for (Server_Card *moved : zone(player, to)->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    /// Declares @p card against @p defender, confirms attackers and has the defender confirm no blocks.
    void attack(Server_Card *card, int defender)
    {
        game->setActivePhase(kDeclareAttackers);
        Command_DeclareAttacker declareCmd;
        declareCmd.set_card_id(card->getId());
        declareCmd.set_defender_player_id(defender);
        declareCmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(declareCmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        Command_ConfirmCombat confirmCmd;
        confirmCmd.set_step(Command_ConfirmCombat::ATTACKERS);
        confirmCmd.set_unconfirm(false);
        GameEventStorage confirmed;
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirmCmd, rc, confirmed), Response::RespOk);
        confirmed.sendToGame(game);
        game->setActivePhase(kDeclareBlockers);
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage blocked;
        EXPECT_EQ(players[1]->cmdConfirmCombat(blocks, rc, blocked), Response::RespOk);
        blocked.sendToGame(game);
    }

    /// Deals the declared combat damage and returns the events.
    Response::ResponseCode dealCombatDamage(GameEventStorage &dealt)
    {
        Command_DealCombatDamage damage;
        return players[0]->cmdDealCombatDamage(damage, rc, dealt);
    }

    /// Fills the player's mana pool from the mana counters (the pool the pay step spends).
    static void addMana(Server_Player *player, QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        const Server_Counter *counter = player->getCounters().value(id, nullptr);
        ASSERT_NE(counter, nullptr) << "no mana counter " << letter.toLatin1();
        Command_SetCounter cmd;
        cmd.set_counter_id(id);
        cmd.set_value(counter->getCount() + amount);
        ResponseContainer counterRc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdSetCounter(cmd, counterRc, ges), Response::RespOk);
    }

    /// Puts @p name into A's hand and moves it to the stack (a cast; the cost is paid by payCost).
    Server_Card *castFromHand(const QString &name)
    {
        Server_Card *card = put(players[0], name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        if (players[0]->processGameCommand(command, rc, ges) != Response::RespOk) {
            return nullptr;
        }
        ges.sendToGame(game);
        return card;
    }

    /// Pays @p spell's cost from @p colorless mana of the pool, which records the mana spent on it.
    Response::ResponseCode payCost(Server_Card *spell, int colorless)
    {
        Command_PayCost pay;
        pay.set_card_id(spell->getId());
        pay.mutable_payment()->set_c(colorless);
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->cmdPayCost(pay, rc, ges);
        if (code != Response::RespOk) {
            QStringList why = QStringList(notices(ges));
            if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
                for (const std::string &issue : re->issues()) {
                    why << QString::fromStdString(issue);
                }
            }
            ADD_FAILURE() << why.join(QStringLiteral(" | ")).toStdString();
        }
        return code;
    }

    /// The first offered trigger on A's stack, or null.
    Server_Card *firstOffer() const
    {
        for (Server_Card *each : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (each->isOfferedTrigger()) {
                return each;
            }
        }
        return nullptr;
    }

    Response::ResponseCode resolve(Server_Card *offer, GameEventStorage &asked)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        return players[0]->cmdResolveCard(cmd, rc, asked);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    /// The log notices a command produced, for failure messages.
    static QString notices(const GameEventStorage &ges)
    {
        QStringList out;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                out << QString::fromStdString(notice.reason());
            }
        }
        return out.join(QStringLiteral(" | "));
    }
};

} // namespace

// Ingest is the combat-damage trigger that exiles the top card of the player it hit; the exile and the damage
// undo together.
TEST_F(CastAndDamageKeywordsTest, IngestExilesTheTopCardOfTheDamagedPlayer)
{
    startGame();
    Server_Card *ingestor = put(players[0], "Test Ingestor");
    ASSERT_NE(ingestor, nullptr);
    ingestor->setPT(QStringLiteral("2/2")); // the script's P/T, as the game would have read it from card data
    const int libraryBefore = zone(players[1], ZoneNames::DECK)->getCards().size();
    attack(ingestor, players[1]->getPlayerId());
    GameEventStorage dealt;
    ASSERT_EQ(dealCombatDamage(dealt), Response::RespOk) << notices(dealt).toStdString();
    EXPECT_EQ(life(players[1]), 38);
    Server_Card *offer = firstOffer();
    ASSERT_NE(offer, nullptr) << "the combat damage offers Ingest";
    GameEventStorage asked;
    ASSERT_EQ(resolve(offer, asked), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), libraryBefore - 1);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), libraryBefore);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
}

// Increment reads the mana spent on the triggering spell: two mana against a 1/1 is greater than its power, so
// the source gets a +1/+1 counter.
TEST_F(CastAndDamageKeywordsTest, IncrementCountersWhenTheSpellCostMoreThanItsPower)
{
    startGame();
    Server_Card *incrementer = put(players[0], "Test Incrementer");
    ASSERT_NE(incrementer, nullptr);
    game->setActivePhase(3); // main phase: the spell can be cast
    addMana(players[0], QLatin1Char('C'), 2);
    Server_Card *spell = castFromHand("Test Bolt");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(payCost(spell, 2), Response::RespOk);
    ASSERT_FALSE(spell->getManaSpent().isEmpty()) << "the pay step records the mana on the spell";
    Server_Card *offer = firstOffer();
    ASSERT_NE(offer, nullptr) << "the cast offers Increment";
    GameEventStorage asked;
    ASSERT_EQ(resolve(offer, asked), Response::RespOk);
    EXPECT_EQ(countOf(incrementer, "+1/+1"), 1) << notices(asked).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(incrementer, "+1/+1"), 0);
}

TEST_F(CastAndDamageKeywordsTest, IncrementPutsNoCounterWhenTheSpellCostNoMore)
{
    startGame();
    Server_Card *incrementer = put(players[0], "Test Incrementer");
    ASSERT_NE(incrementer, nullptr);
    game->setActivePhase(3);
    addMana(players[0], QLatin1Char('C'), 1);
    Server_Card *spell = castFromHand("Test Cheap");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(payCost(spell, 1), Response::RespOk);
    ASSERT_FALSE(spell->getManaSpent().isEmpty()) << "the pay step records the mana on the spell";
    if (Server_Card *offer = firstOffer()) {
        GameEventStorage asked;
        ASSERT_EQ(resolve(offer, asked), Response::RespOk);
    }
    EXPECT_EQ(countOf(incrementer, "+1/+1"), 0) << "1 mana is not greater than the 1/1's power";
}

// Extort is recognised but not expanded: the drain's matching gain reads the life the drain took (AFLifeLost),
// which no server reader fills, so the keyword stays manual rather than draining without the gain.
TEST_F(CastAndDamageKeywordsTest, ExtortIsRecognisedButStaysManual)
{
    const auto lookup = server.library.find("Test Extorter");
    ASSERT_TRUE(lookup);
    const QList<rules::KeywordSupport> lines = rules::checkSupport(lookup.script->faces[lookup.face]).keywordLines;
    ASSERT_EQ(lines.size(), 1);
    EXPECT_TRUE(lines[0].recognised);
    EXPECT_FALSE(lines[0].parsed);
    EXPECT_TRUE(lines[0].reasons.contains("keyword:Extort.aflifelost"))
        << lines[0].reasons.join(",").toStdString();
}
