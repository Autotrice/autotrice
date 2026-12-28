/** @file train_t8_573_warp_cheap_cast_from_hand_exiled_at_test.cpp
 *  @brief Warp (CR 702.185): a creature cast from hand for its warp cost is exiled at the next end step and may be cast
 *         from exile on a later turn, never the same turn. A card another effect exiled has no such permission.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/spell_ability_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng;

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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            seen.append(event);
        }
    }
    QList<GameEvent> seen; ///< every game event this client was sent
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"plains", "Name:Plains\nTypes:Basic Land Plains\n"},
    {"stalker", "Name:Test Stalker\nManaCost:3 W\nTypes:Creature Drix\nPT:2/3\nK:Warp:1 W\n"},
    {"elite", "Name:Test Elite\nManaCost:X G G\nTypes:Creature Insect\nPT:0/0\nK:Warp:X G\n"},
    {"twin",
     "Name:Test Twin\nManaCost:3 U\nTypes:Sorcery\nA:SP$ CopySpellAbility | ValidTgts$ Card | TargetType$ Spell\n"},
    {"kill", "Name:Test Kill\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Stalker", "Test Stalker", "Test Elite", "Test Twin", "Test Kill"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Plains", "main");
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kEndStep = 10;

class WarpTest : public ::testing::Test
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
        keepAllOpeningHands(game);
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        if (qstrcmp(to, ZoneNames::STACK) == 0) {
            // A spell is cast from the hand (dash is for a hand cast only): draw it there first if it is in the
            // library.
            bool inHand = false;
            for (const Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
                inHand = inHand || card->getName() == name;
            }
            if (!inHand) {
                put(player, name, ZoneNames::HAND);
            }
        }
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode code = send(player, command, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Pays for @p spell from a pool of @p white white and @p green green mana; @p alt picks the alternative cost, @p x
    /// is the announced X (negative: none).
    Response_PayCost
    pay(Server_Player *player, const Server_Card *spell, bool alt, int white, int green = 0, int x = -1)
    {
        setPool(player, "w", white);
        setPool(player, "g", green);
        setPool(player, "r", 0);
        setPool(player, "b", 0);
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_alt_cost(alt);
        if (x >= 0) {
            cmd.set_x(x);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        player->cmdPayCost(cmd, rc, ges);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? *response : Response_PayCost();
    }

    /// Moves @p card from the stack to its controller's battlefield; returns what is left to be done by hand.
    QStringList enter(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        EXPECT_EQ(send(player, command, ges), Response::RespOk);
        QStringList reasons;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                reasons << QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return reasons;
    }

    void resolveCard(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        EXPECT_EQ(send(player, command), Response::RespOk);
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

    void resolveOnlyOffer(Server_Player *player)
    {
        const QList<Server_Card *> all = offers(player);
        ASSERT_EQ(all.size(), 1);
        resolveCard(player, all.first());
    }

    /// The permissions @p player is shown for a card of theirs in exile.
    bool mayCastFromExile(Server_Player *player, const Server_Card *card)
    {
        for (const auto &p : serverrules::playPermissionsOf(game, server.library, player->getPlayerId())) {
            if (p.cardId == card->getId() && p.zone == QLatin1String(ZoneNames::EXILE)) {
                return true;
            }
        }
        return false;
    }

    /// Warp-casts "Test Stalker" and puts it on the battlefield; its enter trigger (none here) is resolved.
    Server_Card *warpStalker(Server_Player *player)
    {
        Server_Card *card = put(player, "Test Stalker", ZoneNames::STACK);
        if (!card) {
            return nullptr;
        }
        EXPECT_TRUE(pay(player, card, true, 2).paid());
        EXPECT_TRUE(card->isWarped());
        EXPECT_TRUE(enter(player, card).isEmpty());
        for (Server_Card *offer : offers(player)) {
            resolveCard(player, offer);
        }
        return card;
    }

    static bool in(Server_Player *player, const char *name, const Server_Card *card)
    {
        return zone(player, name)->getCards().contains(const_cast<Server_Card *>(card));
    }
};

TEST_F(WarpTest, WarpCastCostsTheWarpCostAndIsExiledAtTheEndStep)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Stalker", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(pay(p, card, true, 2).paid());
    EXPECT_EQ(pool(p, "w"), 0) << "{1}{W} charged, not {3}{W}";
    EXPECT_TRUE(card->isWarped());
    EXPECT_TRUE(enter(p, card).isEmpty());
    for (Server_Card *offer : offers(p)) {
        resolveCard(p, offer);
    }
    ASSERT_TRUE(in(p, ZoneNames::TABLE, card));
    EXPECT_TRUE(card->isWarped());
    game->setActivePhase(kEndStep);
    resolveOnlyOffer(p);
    EXPECT_TRUE(in(p, ZoneNames::EXILE, card));
    EXPECT_FALSE(card->isWarped());
}

TEST_F(WarpTest, ItMayBeCastFromExileOnALaterTurnNotTheSame)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = warpStalker(p);
    ASSERT_NE(card, nullptr);
    game->setActivePhase(kEndStep);
    resolveOnlyOffer(p);
    ASSERT_TRUE(in(p, ZoneNames::EXILE, card));
    EXPECT_FALSE(mayCastFromExile(p, card)) << "not the turn it was exiled";
    game->nextTurn(true);
    game->nextTurn(true);
    ASSERT_TRUE(in(p, ZoneNames::EXILE, card));
    EXPECT_TRUE(mayCastFromExile(p, card)) << "a later turn";

    game->setActivePhase(3);
    move(p, card, ZoneNames::EXILE, ZoneNames::STACK);
    EXPECT_TRUE(pay(p, card, false, 4).paid());
    EXPECT_EQ(pool(p, "w"), 0) << "the normal {3}{W}";
    EXPECT_FALSE(card->isWarped());
    GameCommand undo;
    undo.MutableExtension(Command_UndoMana::ext);
    EXPECT_EQ(send(p, undo), Response::RespOk);
    EXPECT_EQ(pool(p, "w"), 4);
    EXPECT_TRUE(pay(p, card, false, 4).paid());
    EXPECT_TRUE(enter(p, card).isEmpty()) << "not told it may have been warped";
    EXPECT_TRUE(in(p, ZoneNames::TABLE, card));
    game->setActivePhase(kEndStep);
    EXPECT_TRUE(offers(p).isEmpty()) << "cast normally, so it stays";
}

TEST_F(WarpTest, ACopyOfAWarpedSpellIsWarped)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *original = put(p, "Test Stalker", ZoneNames::STACK);
    ASSERT_NE(original, nullptr);
    ASSERT_TRUE(pay(p, original, true, 2).paid());
    Server_Card *twin = put(p, "Test Twin", ZoneNames::STACK);
    ASSERT_NE(twin, nullptr);
    GameCommand command;
    auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
    arrow->set_start_player_id(p->getPlayerId());
    arrow->set_start_zone(ZoneNames::STACK);
    arrow->set_start_card_id(twin->getId());
    arrow->set_target_player_id(p->getPlayerId());
    arrow->set_target_zone(ZoneNames::STACK);
    arrow->set_target_card_id(original->getId());
    ASSERT_EQ(send(p, command), Response::RespOk);
    resolveCard(p, twin);
    Server_Card *copy = nullptr;
    for (Server_Card *c : zone(p, ZoneNames::STACK)->getCards()) {
        if (c->getDestroyOnZoneChange()) {
            copy = c;
        }
    }
    ASSERT_NE(copy, nullptr);
    EXPECT_TRUE(copy->isWarped());
}

TEST_F(WarpTest, ThePermissionEndsWhenTheCardLeavesExile)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = warpStalker(p);
    ASSERT_NE(card, nullptr);
    game->setActivePhase(kEndStep);
    resolveOnlyOffer(p);
    game->nextTurn(true);
    game->nextTurn(true);
    ASSERT_TRUE(mayCastFromExile(p, card));
    move(p, card, ZoneNames::EXILE, ZoneNames::HAND);
    EXPECT_FALSE(mayCastFromExile(p, card));
    move(p, card, ZoneNames::HAND, ZoneNames::EXILE);
    EXPECT_FALSE(mayCastFromExile(p, card)) << "a new object in exile has no permission";
}

TEST_F(WarpTest, CastNormallyIsNotExiledAndAnotherEffectsExileGivesNoPermission)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Stalker", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(pay(p, card, false, 4).paid());
    EXPECT_FALSE(card->isWarped());
    EXPECT_TRUE(enter(p, card).isEmpty());
    game->setActivePhase(kEndStep);
    EXPECT_TRUE(offers(p).isEmpty());
    EXPECT_TRUE(in(p, ZoneNames::TABLE, card));
    move(p, card, ZoneNames::TABLE, ZoneNames::EXILE);
    game->nextTurn(true);
    game->nextTurn(true);
    EXPECT_FALSE(mayCastFromExile(p, card));
}

TEST_F(WarpTest, AWarpCardPaidByHandIsToldTheExileWillNotHappen)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Stalker", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    EXPECT_FALSE(card->isWarped());
    const QStringList notices = enter(p, card);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_TRUE(notices.first().contains(QStringLiteral("warp cost")));
    EXPECT_TRUE(in(p, ZoneNames::TABLE, card));
    game->setActivePhase(kEndStep);
    EXPECT_TRUE(offers(p).isEmpty());
    EXPECT_TRUE(in(p, ZoneNames::TABLE, card));
}

TEST_F(WarpTest, AWarpedPermanentExiledByAnotherEffectBeforeTheEndStepGivesNoPermission)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = warpStalker(p);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::TABLE, ZoneNames::EXILE);
    game->setActivePhase(kEndStep);
    if (!offers(p).isEmpty()) {
        resolveOnlyOffer(p);
    }
    game->nextTurn(true);
    game->nextTurn(true);
    EXPECT_FALSE(mayCastFromExile(p, card)) << "only the warp exile grants the later-turn cast";
}

TEST_F(WarpTest, ALeavingWarpedPermanentIsNotExiledAgain)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = warpStalker(p);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::TABLE, ZoneNames::HAND);
    EXPECT_FALSE(card->isWarped());
    game->setActivePhase(kEndStep);
    EXPECT_TRUE(in(p, ZoneNames::HAND, card));
    EXPECT_FALSE(mayCastFromExile(p, card));
}

TEST_F(WarpTest, UndoingThePaymentClearsTheRecord)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Stalker", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(pay(p, card, true, 2).paid());
    ASSERT_TRUE(card->isWarped());
    GameCommand command;
    command.MutableExtension(Command_UndoMana::ext);
    EXPECT_EQ(send(p, command), Response::RespOk);
    EXPECT_FALSE(card->isWarped());
}

TEST_F(WarpTest, XInTheWarpCostIsPaid)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Elite", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(pay(p, card, true, 0, 4, 3).paid());
    EXPECT_TRUE(card->isWarped());
    EXPECT_EQ(pool(p, "g"), 0) << "{3}{G}: X is three";
}

TEST(WarpSelectorTest, SpellWarpIsASupportedCastMode)
{
    EXPECT_TRUE(rules::SpellAbilitySelector::parse(QStringLiteral("Spell.Warp")).isSupported());
    EXPECT_TRUE(rules::castModeIsRun(QStringLiteral("Warp")));
}

TEST(WarpSelectorTest, TheWarpCostIsOfferedFromHandAndFromAGraveyardThroughAWarpPermission)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test Culler\nManaCost:2 B\nTypes:Creature Drix\nPT:2/2\nK:Warp:1 B\n"));
    ASSERT_FALSE(script.faces.isEmpty());
    bool found = false;
    for (const rules::ScriptAbility &line : script.faces.first().statics) {
        if (line.param(QStringLiteral("Warp")) == QLatin1String("True")) {
            found = true;
            EXPECT_EQ(line.param(QStringLiteral("EffectZone")), QStringLiteral("Hand,Graveyard"));
        }
    }
    EXPECT_TRUE(found);
}

TEST(WarpSelectorTest, TheLaterTurnPermissionBelongsToTheCardOwner)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test Culler\nManaCost:2 B\nTypes:Creature Drix\nPT:2/2\nK:Warp:1 B\n"));
    ASSERT_FALSE(script.faces.isEmpty());
    const QString line = script.faces.first().svars.value(QStringLiteral("WarpPlay"));
    EXPECT_TRUE(line.contains(QStringLiteral("MayPlayPlayer$ CardOwner"))) << "CR 702.185a: its owner may cast it";
}

} // namespace
