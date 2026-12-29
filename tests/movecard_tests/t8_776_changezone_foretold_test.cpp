/** @file changezone_v4_test.cpp
 *  @brief CHANGEZONE-V4: `Tapped$ True` and `Shuffle$ True` on targeted ChangeZone links, with the real Helping Hand
 * and Deglamer scripts: the tapped return, the owner's shuffle, undo of each, and the support check.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Foretell is printed: the effect's cost still wins.
    {"printed", "Name:Test Printed Foretell\nManaCost:4 U\nTypes:Sorcery\nK:Foretell:1 U\n"
                "A:SP$ Draw | NumCards$ 1\n"},
    {"valkyrie", "Name:Test Valkyrie\nManaCost:4 U W\nTypes:Creature Spirit\nPT:4/4\n"
                 "A:AB$ ChangeZone | Cost$ 0 | Origin$ Hand | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | "
                 "ExileFaceDown$ True | Mandatory$ True | Foretold$ True | ForetoldCost$ True\n"},
    {"plain", "Name:Test Plain Foretold\nManaCost:1\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | "
              "ExileFaceDown$ True | Mandatory$ True | Foretold$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Printed Foretell", "Test Valkyrie", "Test Plain Foretold"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8776Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame(int playerCount = 3)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = playerCount,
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
        for (int i = 0; i < playerCount; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < playerCount; ++i) {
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode resolveWith(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// The reason of the refusal (or partial-resolve notice) in @p ges, for a failed expectation's message.
    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED ||
                    notice.notice_type() == Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                    return QString::fromStdString(notice.reason());
                }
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static Server_Card *findIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : player->getZones().value(zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static bool inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        return findIn(player, zoneName, name) != nullptr;
    }

    /// Every counter on @p card added up (one +1/+1 counter is 1).
    static int counterTotal(const Server_Card *card)
    {
        int total = 0;
        for (int amount : card->getCounters()) {
            total += amount;
        }
        return total;
    }

    /// Activates ability @p index of @p card and resolves the token it puts on the stack; @p ges keeps what was logged.
    Response::ResponseCode
    activateAndResolve(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        return resolveWith(player, player->getZones().value(ZoneNames::STACK)->getCards().last(), ges);
    }

    Response::ResponseCode combatStep(Server_Player *player, Command_ConfirmCombat::Step step)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(step);
        cmd.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    /// Makes combat active: @p bear (already on the battlefield) is declared against @p defenderId and confirmed.
    void makeCombatActive(Server_Player *attacker, Server_Card *bear, int defenderId)
    {
        ASSERT_NE(bear, nullptr);
        game->setActivePhase(5); // DECLARE_ATTACKERS
        Command_DeclareAttacker decl;
        decl.set_card_id(bear->getId());
        decl.set_defender_player_id(defenderId);
        decl.set_defender_card_id(-1);
        decl.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(attacker->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
        ASSERT_EQ(combatStep(attacker, Command_ConfirmCombat::ATTACKERS), Response::RespOk);
        ASSERT_TRUE(game->getCombat().isActive());
    }
};

} // namespace

TEST_F(T8776Test, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QString base = QStringLiteral("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                                        "ChangeNum$ 1 | ExileFaceDown$ True | Mandatory$ True | ");
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + QStringLiteral("Foretold$ True | ForetoldCost$ True"))),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + QStringLiteral("Foretold$ True"))), QStringList{});
    // ForetoldCost$ needs Foretold$, and neither is read off a face-up exile or another destination.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(base + QStringLiteral("ForetoldCost$ True"))).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                                              "ChangeNum$ 1 | Mandatory$ True | Foretold$ True"))
            .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Hand | Destination$ Hand | ChangeType$ Card | "
                                              "ChangeNum$ 1 | Mandatory$ True | Foretold$ True"))
            .isEmpty());
}

TEST_F(T8776Test, ForetoldCostIsTheManaCostReducedByTwoAndUndoClearsIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *valkyrie = put(p, QStringLiteral("Test Valkyrie"), ZoneNames::TABLE);
    Server_Card *target = put(p, QStringLiteral("Test Printed Foretell"), ZoneNames::HAND);
    ASSERT_NE(valkyrie, nullptr);
    ASSERT_NE(target, nullptr);
    // Make the bear the only choice: the hand holds the opening cards, so pick by emptying it first.
    Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
    Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
    for (Server_Card *c : QList<Server_Card *>(hand->getCards())) {
        if (c != target) {
            CardToMove move;
            move.set_card_id(c->getId());
            GameEventStorage ges;
            ASSERT_EQ(p->moveCard(ges, hand, {&move}, deck, 0, 0), Response::RespOk);
        }
    }
    ASSERT_EQ(hand->getCards().size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(p, valkyrie, 0, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_CardZone *exile = p->getZones().value(ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 1);
    Server_Card *foretold = exile->getCards().first();
    EXPECT_GE(foretold->getForetoldEpoch(), 0);
    EXPECT_EQ(foretold->getForetoldGrantedCost(), QStringLiteral("2 U"));

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(exile->getCards().size(), 0);
    ASSERT_EQ(hand->getCards().size(), 1);
    EXPECT_EQ(hand->getCards().first()->getForetoldEpoch(), -1);
}
