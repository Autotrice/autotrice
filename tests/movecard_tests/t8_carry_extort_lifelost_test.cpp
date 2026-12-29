/** @file t8_carry_extort_lifelost_test.cpp
 *  @brief K:Extort drains each opponent for 1 when its controller casts a spell and pays {W/B}; the gain reads
 *         AFLifeLost, the life the drain really took. Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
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
    {"extorter", "Name:Test Extorter\nManaCost:1 W/B\nTypes:Creature Human Cleric\nPT:1/2\nK:Extort\n"},
    {"bolt", "Name:Test Bolt\nManaCost:2\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2 B\nTypes:Enchantment\n"
                "R:Event$ LifeReduced | ValidPlayer$ Opponent | PlayerTurn$ True | ReplaceWith$ LoseTwice | ActiveZones$ Battlefield | "
                "Description$ x\n"
                "SVar:LoseTwice:DB$ ReplaceEffect | VarName$ Amount | VarValue$ ReplaceCount$Amount/Twice\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Extorter", "Test Bolt", "Test Doubler"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ExtortLifeLostTest : public ::testing::Test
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
        keepAllOpeningHands(game);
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

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(game->getPendingResolve() ? game->getPendingResolve()->promptId : 0);
        cmd.add_option(option);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }
};

} // namespace

// Casting a spell offers Extort; paying {W/B} drains each of the two opponents for 1 and the controller gains the
// 2 life those drains took (AFLifeLost). One undo takes the whole drain, the gain and the mana back.
TEST_F(ExtortLifeLostTest, PayingDrainsEachOpponentAndGainsTheLifeLost)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Extorter"), nullptr);
    game->setActivePhase(3);
    addMana(players[0], QLatin1Char('C'), 2);
    Server_Card *spell = castFromHand("Test Bolt");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(payCost(spell, 2), Response::RespOk);
    addMana(players[0], QLatin1Char('W'), 1);
    Server_Card *offer = firstOffer();
    ASSERT_NE(offer, nullptr) << "the cast offers Extort";
    GameEventStorage asked;
    ASSERT_EQ(resolve(offer, asked), Response::RespOk) << notices(asked).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the controller is asked whether to pay";
    GameEventStorage paid;
    const auto code = answer(0, paid);
    ASSERT_EQ(code, Response::RespOk) << "error: code " << int(code) << " " << notices(paid).toStdString().substr(0, 400);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(life(players[1]), 39);
    EXPECT_EQ(life(players[2]), 39);
    EXPECT_EQ(life(players[0]), 42) << notices(paid).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(ExtortLifeLostTest, DecliningToPayDrainsNobody)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Extorter"), nullptr);
    game->setActivePhase(3);
    addMana(players[0], QLatin1Char('C'), 2);
    Server_Card *spell = castFromHand("Test Bolt");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(payCost(spell, 2), Response::RespOk);
    Server_Card *offer = firstOffer();
    ASSERT_NE(offer, nullptr);
    GameEventStorage asked;
    ASSERT_EQ(resolve(offer, asked), Response::RespOk) << notices(asked).toStdString();
    if (game->getPendingResolve()) {
        GameEventStorage declined;
        ASSERT_EQ(answer(1, declined), Response::RespOk) << notices(declined).toStdString();
    }
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
}

// The drain goes through the life-loss replacements the mutator applies: with every opponent's loss doubled, each
// opponent loses 2 and the controller gains the 4 the drains really took.
TEST_F(ExtortLifeLostTest, DoubledDrainGainsWhatWasReallyLost)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Extorter"), nullptr);
    ASSERT_NE(put(players[0], "Test Doubler"), nullptr);
    game->setActivePhase(3);
    addMana(players[0], QLatin1Char('C'), 2);
    Server_Card *spell = castFromHand("Test Bolt");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(payCost(spell, 2), Response::RespOk);
    addMana(players[0], QLatin1Char('W'), 1);
    Server_Card *offer = firstOffer();
    ASSERT_NE(offer, nullptr);
    GameEventStorage asked;
    ASSERT_EQ(resolve(offer, asked), Response::RespOk) << notices(asked).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage paid;
    const auto code = answer(0, paid);
    ASSERT_EQ(code, Response::RespOk) << "error: code " << int(code) << " " << notices(paid).toStdString().substr(0, 400);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(life(players[2]), 38);
    EXPECT_EQ(life(players[0]), 44) << notices(paid).toStdString();
}

namespace
{
QStringList lifeLostReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
}
} // namespace

// Count$AFLifeLost is read only by a GainLife link after a LoseLife link of its chain; any other reader has nothing
// recorded and stays manual.
TEST(ExtortLifeLostSupport, OnlyAGainAfterALoseLifeReadsAFLifeLost)
{
    EXPECT_FALSE(lifeLostReasons(QStringLiteral("Name:Test Drain\nManaCost:1 B\nTypes:Sorcery\n"
                                                "A:SP$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1 | "
                                                "SubAbility$ Gain\nSVar:Gain:DB$ GainLife | LifeAmount$ X\n"
                                                "SVar:X:Count$AFLifeLost\n"))
                     .contains(QStringLiteral("count:AFLifeLost")));
    // No LoseLife before it.
    EXPECT_TRUE(lifeLostReasons(QStringLiteral("Name:Test Gain Only\nManaCost:1 B\nTypes:Sorcery\n"
                                               "A:SP$ GainLife | LifeAmount$ X\nSVar:X:Count$AFLifeLost\n"))
                    .contains(QStringLiteral("count:AFLifeLost")));
    // Not a GainLife reader.
    EXPECT_TRUE(lifeLostReasons(QStringLiteral("Name:Test Draw Lost\nManaCost:1 B\nTypes:Sorcery\n"
                                               "A:SP$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1 | "
                                               "SubAbility$ Draw\nSVar:Draw:DB$ Draw | NumCards$ X\n"
                                               "SVar:X:Count$AFLifeLost\n"))
                    .contains(QStringLiteral("count:AFLifeLost")));
}
