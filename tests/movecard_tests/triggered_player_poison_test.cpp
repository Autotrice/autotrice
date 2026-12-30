/** @file triggered_player_poison_test.cpp
 *  @brief TRIGGERED-PLAYER-DEFINED: combat damage gives the damaged player poison and reveals the damaged player's
 * hand. Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
                reasons.append(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
            }
        }
    }
    QList<int> notices;
    QStringList reasons;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"viper",
     "Name:Test Viper\nManaCost:1 B\nTypes:Creature Snake\nPT:1/1\n"
     "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
     "Execute$ TrigPoison | TriggerZones$ Battlefield | TriggerDescription$ That player gets two poison counters.\n"
     "SVar:TrigPoison:DB$ Poison | Defined$ TriggeredTarget | Num$ 2\n"},
    {"walker", "Name:Test Walker\nManaCost:1 U\nTypes:Creature Ninja\nPT:1/1\n"
               "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
               "Execute$ TrigLook | TriggerZones$ Battlefield | TriggerDescription$ That player reveals their hand.\n"
               "SVar:TrigLook:DB$ RevealHand | Defined$ TriggeredTarget\n"},
    {"assassin", "Name:Test Assassin\nManaCost:1 B\nTypes:Creature Assassin\nPT:1/1\n"
                 "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
                 "Execute$ TrigLose | TriggerZones$ Battlefield | TriggerDescription$ That player loses the game.\n"
                 "SVar:TrigLose:DB$ LosesGame | Defined$ TriggeredTarget\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Viper", "main");
    deck.addCard("Test Walker", "main");
    deck.addCard("Test Assassin", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggeredPlayerPoisonTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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

    void startGame(bool automate = true)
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
                          .commanderRules = true,
                          .automateCardEffects = automate};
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        // The server only knows P/T from the client's card database; tests set it.
                        static const QMap<QString, QString> pts = {
                            {"Test Viper", "1/1"}, {"Test Walker", "1/1"}, {"Test Assassin", "1/1"}};
                        card->setPT(pts.value(name));
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to, int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        if (faceDown >= 0) {
            item->set_face_down(faceDown != 0);
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name, int faceDown = -1)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK, faceDown) : Response::RespNameNotFound;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    /// Puts @p name on player 0's battlefield and declares it against player 1.
    Server_Card *attack(const QString &name)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        return card;
    }

    /// Confirms the attackers, optionally blocks @p attacker with @p blocker, confirms the blockers.
    void toDamage(Server_Card *attacker = nullptr, Server_Card *blocker = nullptr)
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        if (blocker) {
            Command_DeclareBlocker block;
            block.set_card_id(blocker->getId());
            block.set_attacker_player_id(0);
            block.set_attacker_card_id(attacker->getId());
            GameEventStorage g2;
            ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, g2), Response::RespOk);
        }
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage g3;
        ASSERT_EQ(players[1]->cmdConfirmCombat(blocks, rc, g3), Response::RespOk);
    }

    Response::ResponseCode deal()
    {
        Command_DealCombatDamage cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdDealCombatDamage(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

} // namespace

/// The offered trigger of player 0, resolved.
static Response::ResponseCode resolveOffer(Server_Game *game, Server_Player *player, Server_Card *offer)
{
    Command_ResolveCard cmd;
    cmd.set_card_id(offer->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode response = player->cmdResolveCard(cmd, rc, ges);
    ges.sendToGame(game);
    return response;
}

TEST(LifeGameEndHandlerRegistryTest, SetLifeAndExchangesLiveWithLifeAndPoisonWithGameEnd)
{
    const auto &registry = EffectHandlerRegistry::instance();
    const EffectHandler *setLife = registry.find(QStringLiteral("SetLife"));
    ASSERT_NE(setLife, nullptr);
    EXPECT_EQ(registry.find(QStringLiteral("ExchangeLife")), setLife);
    EXPECT_EQ(registry.find(QStringLiteral("ExchangeLifeVariant")), setLife);
    const EffectHandler *poison = registry.find(QStringLiteral("Poison"));
    ASSERT_NE(poison, nullptr);
    EXPECT_NE(poison, setLife);
    EXPECT_EQ(poison->family(), QStringLiteral("GameEnd"));
    EXPECT_EQ(registry.find(QStringLiteral("LosesGame")), poison);
    EXPECT_EQ(registry.find(QStringLiteral("WinsGame")), poison);
    EXPECT_EQ(registry.find(QStringLiteral("GameDrawn")), poison);
}

TEST_F(TriggeredPlayerPoisonTest, SupportCheck)
{
    for (const char *name : {"Test Viper", "Test Walker", "Test Assassin"}) {
        const auto lookup = server.library.find(name);
        ASSERT_TRUE(lookup);
        EXPECT_TRUE(rules::checkSupport(lookup.script->faces[lookup.face]).abilities.value(0).supported) << name;
    }
}

TEST_F(TriggeredPlayerPoisonTest, CombatDamageGivesTheDamagedPlayerPoisonAndUndoTakesItBack)
{
    startGame();
    ASSERT_NE(players[1]->getPoisonCounterId(), -1);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *viper = attack("Test Viper");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    ASSERT_EQ(mine[0]->getOfferedTriggerSource(), viper);
    const auto poison = [&](int who) {
        return players[who]->getCounters().value(players[who]->getPoisonCounterId())->getCount();
    };
    ASSERT_EQ(resolveOffer(game, players[0], mine[0]), Response::RespOk);
    EXPECT_EQ(poison(1), 2);
    EXPECT_EQ(poison(0), 0);
    EXPECT_EQ(poison(2), 0);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(poison(1), 0);
}

TEST_F(TriggeredPlayerPoisonTest, CombatDamageRevealsTheDamagedPlayersHand)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    attack("Test Walker");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    const int before = noticeCount(Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(resolveOffer(game, players[0], mine[0]), Response::RespOk);
    EXPECT_EQ(noticeCount(Event_GameLogNotice::LIBRARY_LOOKED), before + 1);
    EXPECT_TRUE(uis[0]->reasons.contains("B revealed a hand with no cards in it") ||
                std::any_of(uis[0]->reasons.begin(), uis[0]->reasons.end(),
                            [](const QString &r) { return r.startsWith("B revealed their hand"); }))
        << qPrintable(uis[0]->reasons.join(" | "));
}

// DR2e: LosesGame names the damaged player; only that player is asked whether to concede.
TEST_F(TriggeredPlayerPoisonTest, CombatDamageMakesTheDamagedPlayerTheOneAskedToLose)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    attack("Test Assassin");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    Command_ResolveCard cmd;
    cmd.set_card_id(mine[0]->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    QList<int> responders;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext)) {
            responders.append(event.GetExtension(Event_PromptRequest::ext).prompt().responder_player_id());
        }
    }
    ASSERT_FALSE(responders.isEmpty());
    for (int who : responders) {
        EXPECT_EQ(who, players[1]->getPlayerId());
    }
    EXPECT_FALSE(players[1]->getConceded());
}
