/** @file train_t8_577_bestow_cast_as_an_aura_test.cpp
 *  @brief Bestow (CR 702.103): a card cast for its bestow cost is an Aura spell with enchant creature; it attaches on
 *         resolution, becomes a creature again when the host leaves (702.103f) or when its target is illegal on
 *         resolution (702.103e). Cast normally it is a plain creature.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "game/server_rules_support.h"
#include "game/server_sba.h"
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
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
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"eidolon",
     "Name:Test Eidolon\nManaCost:1 B\nTypes:Enchantment Creature Spirit\nPT:1/1\nK:Bestow:4 B\n"
     "K:Deathtouch\n"
     "S:Mode$ Continuous | AffectedDefined$ Enchanted | AddPower$ 1 | AddToughness$ 1 | AddKeyword$ Deathtouch | "
     "Description$ Enchanted creature gets +1/+1 and has deathtouch.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ ReduceCost | ValidCard$ Creature | Type$ Spell | Activator$ You | Amount$ 1\n"},
    {"herald", "Name:Test Herald\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ ReduceCost | ValidCard$ Aura | Type$ Spell | Activator$ You | Amount$ 1\n"},
    {"crypt", "Name:Test Crypt\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T | Produced$ B | RestrictValid$ Spell.Creature\n"},
    {"murder", "Name:Test Murder\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Eidolon", "Test Eidolon", "Test Bear", "Test Bear", "Test Murder", "Test Warden",
                             "Test Herald", "Test Crypt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Mountain", "main");
        deck.addCard("Swamp", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BestowTest : public ::testing::Test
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

    /// Pays for @p spell from a pool of @p red red, @p black black and @p green generic-capable green mana; @p alt
    /// picks the alternative cost.
    Response_PayCost pay(Server_Player *player, const Server_Card *spell, bool alt, int red, int black = 0)
    {
        setPool(player, "r", red);
        setPool(player, "b", black);
        setPool(player, "g", 0);
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_alt_cost(alt);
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

    static bool in(Server_Player *player, const char *name, const Server_Card *card)
    {
        return zone(player, name)->getCards().contains(const_cast<Server_Card *>(card));
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

static constexpr int kBlack = 5;

TEST_F(BestowTest, BestowCastAttachesAsAnAuraAndHostLeavingMakesItACreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Bear");
    ASSERT_NE(host, nullptr);
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    GameCommand command;
    auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
    arrow->set_start_player_id(p->getPlayerId());
    arrow->set_start_zone(ZoneNames::STACK);
    arrow->set_start_card_id(card->getId());
    arrow->set_target_player_id(p->getPlayerId());
    arrow->set_target_zone(ZoneNames::TABLE);
    arrow->set_target_card_id(host->getId());
    ASSERT_EQ(send(p, command), Response::RespOk);
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid());
    EXPECT_TRUE(card->isBestowed());
    const rules::CardFace *onStack = serverrules::faceOf(server.library, card);
    ASSERT_NE(onStack, nullptr);
    EXPECT_TRUE(onStack->types.contains(QStringLiteral("Aura")));
    EXPECT_FALSE(onStack->types.contains(QStringLiteral("Creature")));
    resolveCard(p, card);
    ASSERT_TRUE(in(p, ZoneNames::TABLE, card));
    EXPECT_EQ(card->getParentCard(), host);
    EXPECT_TRUE(card->isBestowed());

    // The host dies: the Aura stays on the battlefield as a creature (CR 702.103f).
    GameCommand dies;
    auto *mv = dies.MutableExtension(Command_MoveCard::ext);
    mv->set_start_player_id(p->getPlayerId());
    mv->set_start_zone(ZoneNames::TABLE);
    mv->mutable_cards_to_move()->add_card()->set_card_id(host->getId());
    mv->set_target_player_id(p->getPlayerId());
    mv->set_target_zone(ZoneNames::GRAVE);
    mv->set_x(0);
    mv->set_y(0);
    ASSERT_EQ(send(p, dies), Response::RespOk);
    EXPECT_TRUE(in(p, ZoneNames::TABLE, card));
    EXPECT_EQ(card->getParentCard(), nullptr);
    EXPECT_FALSE(card->isBestowed());
    const rules::CardFace *after = serverrules::faceOf(server.library, card);
    ASSERT_NE(after, nullptr);
    EXPECT_TRUE(after->types.contains(QStringLiteral("Creature")));
    EXPECT_FALSE(after->types.contains(QStringLiteral("Aura")));
}

TEST_F(BestowTest, TargetGoneOnResolutionItResolvesAsACreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Bear");
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid()); // paid first: the arrow is then judged as an Aura's
    GameCommand command;
    auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
    arrow->set_start_player_id(p->getPlayerId());
    arrow->set_start_zone(ZoneNames::STACK);
    arrow->set_start_card_id(card->getId());
    arrow->set_target_player_id(p->getPlayerId());
    arrow->set_target_zone(ZoneNames::TABLE);
    arrow->set_target_card_id(host->getId());
    ASSERT_EQ(send(p, command), Response::RespOk);
    move(p, host, ZoneNames::TABLE, ZoneNames::GRAVE);
    resolveCard(p, card);
    ASSERT_TRUE(in(p, ZoneNames::TABLE, card));
    EXPECT_EQ(card->getParentCard(), nullptr);
    EXPECT_FALSE(card->isBestowed());
    const rules::CardFace *face = serverrules::faceOf(server.library, card);
    ASSERT_NE(face, nullptr);
    EXPECT_TRUE(face->types.contains(QStringLiteral("Creature")));
}

TEST_F(BestowTest, CastNormallyItIsAPlainCreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(pay(p, card, false, 0, 2).paid());
    EXPECT_FALSE(card->isBestowed());
    resolveCard(p, card);
    ASSERT_TRUE(in(p, ZoneNames::TABLE, card));
    EXPECT_EQ(card->getParentCard(), nullptr);
    const rules::CardFace *face = serverrules::faceOf(server.library, card);
    ASSERT_NE(face, nullptr);
    EXPECT_TRUE(face->types.contains(QStringLiteral("Creature")));
}

TEST_F(BestowTest, UndoingThePaymentClearsTheBestowedMark)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid());
    ASSERT_TRUE(card->isBestowed());
    GameCommand command;
    command.MutableExtension(Command_UndoMana::ext);
    ASSERT_EQ(send(p, command), Response::RespOk);
    EXPECT_FALSE(card->isBestowed());
}

} // namespace

/// Draws the targeting arrow from @p spell, on @p p's stack, at @p target on the same player's battlefield.
static GameCommand arrowCommand(Server_Player *p, const Server_Card *spell, const Server_Card *target)
{
    GameCommand command;
    auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
    arrow->set_start_player_id(p->getPlayerId());
    arrow->set_start_zone(ZoneNames::STACK);
    arrow->set_start_card_id(spell->getId());
    arrow->set_target_player_id(p->getPlayerId());
    arrow->set_target_zone(ZoneNames::TABLE);
    arrow->set_target_card_id(target->getId());
    return command;
}

static void undoResolve(Server_Player *p)
{
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdUndoResolve(undo, rc, ges), Response::RespOk);
}

// CR 702.103e: the target is still there but illegal.
TEST_F(BestowTest, TargetIllegalOnResolutionItResolvesAsACreatureAndUndoKeepsBestow)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Bear");
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid());
    ASSERT_EQ(send(p, arrowCommand(p, card, host)), Response::RespOk);
    host->setCardRef({QStringLiteral("Forest"), QString()});
    resolveCard(p, card);
    ASSERT_TRUE(in(p, ZoneNames::TABLE, card));
    EXPECT_EQ(card->getParentCard(), nullptr);
    EXPECT_FALSE(card->isBestowed());
    undoResolve(p);
    ASSERT_TRUE(in(p, ZoneNames::STACK, card));
    EXPECT_TRUE(card->isBestowed());
}

TEST_F(BestowTest, UndoingTheResolveKeepsTheSpellBestowed)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Bear");
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(card, nullptr);
    ASSERT_EQ(send(p, arrowCommand(p, card, host)), Response::RespOk);
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid());
    resolveCard(p, card);
    ASSERT_EQ(card->getParentCard(), host);
    undoResolve(p);
    ASSERT_TRUE(in(p, ZoneNames::STACK, card));
    EXPECT_TRUE(card->isBestowed());
}

// The host leaving unattaches the Aura and ends the bestow; undoing that resolve must give both back.
TEST_F(BestowTest, UndoingASpellThatRemovedTheHostKeepsTheAuraBestowed)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Bear");
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(card, nullptr);
    ASSERT_EQ(send(p, arrowCommand(p, card, host)), Response::RespOk);
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid());
    resolveCard(p, card);
    ASSERT_EQ(card->getParentCard(), host);
    Server_Card *murder = put(p, "Test Murder", ZoneNames::STACK);
    ASSERT_NE(murder, nullptr);
    ASSERT_EQ(send(p, arrowCommand(p, murder, host)), Response::RespOk);
    resolveCard(p, murder);
    ASSERT_EQ(card->getParentCard(), nullptr);
    ASSERT_FALSE(card->isBestowed());
    undoResolve(p);
    ASSERT_NE(card->getParentCard(), nullptr);
    EXPECT_EQ(card->getParentCard()->getName(), QStringLiteral("Test Bear"));
    EXPECT_TRUE(card->isBestowed());
    const rules::CardFace *face = serverrules::faceOf(server.library, card);
    ASSERT_NE(face, nullptr);
    EXPECT_TRUE(face->types.contains(QStringLiteral("Aura")));
    EXPECT_FALSE(face->types.contains(QStringLiteral("Creature")));
}

// CR 205.3m: without the Creature type it has no creature types either.
TEST_F(BestowTest, ABestowedSpellHasNoCreatureTypes)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid());
    const rules::CardFace *face = serverrules::faceOf(server.library, card);
    ASSERT_NE(face, nullptr);
    EXPECT_FALSE(face->types.contains(QStringLiteral("Spirit")));
    EXPECT_TRUE(face->types.contains(QStringLiteral("Enchantment")));
}

// The arrow drawn before paying is the spell's target once the bestow cost is paid.
TEST_F(BestowTest, ArrowDrawnBeforePayingStillCountsWhenTheTargetLeaves)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Bear");
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(card, nullptr);
    ASSERT_EQ(send(p, arrowCommand(p, card, host)), Response::RespOk);
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid());
    move(p, host, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_EQ(card->getVanishedTargets(), 1);
    resolveCard(p, card);
    ASSERT_TRUE(in(p, ZoneNames::TABLE, card));
    EXPECT_FALSE(card->isBestowed());
}

TEST_F(BestowTest, DetachingItMakesItACreatureAgain)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Bear");
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(card, nullptr);
    ASSERT_EQ(send(p, arrowCommand(p, card, host)), Response::RespOk);
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid());
    resolveCard(p, card);
    ASSERT_EQ(card->getParentCard(), host);
    GameCommand command;
    auto *detach = command.MutableExtension(Command_AttachCard::ext);
    detach->set_start_zone(ZoneNames::TABLE);
    detach->set_card_id(card->getId());
    ASSERT_EQ(send(p, command), Response::RespOk);
    EXPECT_EQ(card->getParentCard(), nullptr);
    EXPECT_FALSE(card->isBestowed());
}

// CR 702.103f: the host stays but can no longer be enchanted.
TEST_F(BestowTest, HostNoLongerACreatureUnattachesItAsACreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Bear");
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(card, nullptr);
    ASSERT_EQ(send(p, arrowCommand(p, card, host)), Response::RespOk);
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid());
    resolveCard(p, card);
    ASSERT_EQ(card->getParentCard(), host);
    host->setCardRef({QStringLiteral("Forest"), QString()});
    GameEventStorage ges;
    runAdvisorySbas(game, server.library, ges, false);
    ges.sendToGame(game);
    ASSERT_TRUE(in(p, ZoneNames::TABLE, card));
    EXPECT_EQ(card->getParentCard(), nullptr);
    EXPECT_FALSE(card->isBestowed());
}

// CR 702.103b: it is an Aura spell, not a creature spell, when its total cost is determined.
TEST_F(BestowTest, ACreatureSpellCostReducerDoesNotApplyToABestowedCast)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Warden"), nullptr);
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    // {4}{B}: four mana is one short, and the refused payment leaves no mark.
    EXPECT_FALSE(pay(p, card, true, 0, kBlack - 1).paid());
    EXPECT_FALSE(card->isBestowed());
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid());
    EXPECT_EQ(pool(p, "b"), 0);
    GameCommand command;
    command.MutableExtension(Command_UndoMana::ext);
    ASSERT_EQ(send(p, command), Response::RespOk);
    EXPECT_EQ(pool(p, "b"), kBlack);
    EXPECT_FALSE(card->isBestowed());
    // Undone, it is a creature spell again: {1}{B} costs {B}.
    ASSERT_TRUE(pay(p, card, false, 0, 1).paid());
    EXPECT_EQ(pool(p, "b"), 0);
}

TEST_F(BestowTest, AnAuraSpellCostReducerAppliesToABestowedCast)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Herald"), nullptr);
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid());
    EXPECT_EQ(pool(p, "b"), 1);
}

TEST_F(BestowTest, CreatureSpellOnlyManaDoesNotPayForABestowedCast)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *crypt = put(p, "Test Crypt");
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(crypt, nullptr);
    ASSERT_NE(card, nullptr);
    Command_TapForMana tap;
    tap.set_card_id(crypt->getId());
    tap.set_ability_index(0);
    tap.add_choice("B");
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdTapForMana(tap, rc, ges), Response::RespOk);
    ASSERT_EQ(pool(p, "b"), 1);
    // Five black in the pool, one of them for creature spells only.
    EXPECT_FALSE(pay(p, card, true, 0, kBlack).paid());
    EXPECT_FALSE(card->isBestowed());
    EXPECT_TRUE(pay(p, card, true, 0, kBlack + 1).paid());
    EXPECT_EQ(pool(p, "b"), 1);
}

/// The permanents @p spell's targeting arrows point at.
static QList<const Server_Card *> targetsOf(Server_Player *p, const Server_Card *spell)
{
    QList<const Server_Card *> targets;
    for (const Server_Arrow *arrow : p->getArrows()) {
        if (arrow->getStartCard() == spell) {
            targets.append(qobject_cast<const Server_Card *>(arrow->getTargetItem()));
        }
    }
    return targets;
}

TEST_F(BestowTest, UndoingAnIllegalTargetResolutionRestoresTheSpellArrow)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Bear");
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid());
    ASSERT_EQ(send(p, arrowCommand(p, card, host)), Response::RespOk);
    host->setCardRef({QStringLiteral("Forest"), QString()});
    resolveCard(p, card);
    ASSERT_TRUE(in(p, ZoneNames::TABLE, card));
    undoResolve(p);
    ASSERT_TRUE(in(p, ZoneNames::STACK, card));
    EXPECT_EQ(targetsOf(p, card), QList<const Server_Card *>{host});
}

TEST_F(BestowTest, UndoingAVanishedTargetResolutionRestoresTheLostTarget)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Bear");
    Server_Card *card = put(p, "Test Eidolon", ZoneNames::STACK);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(pay(p, card, true, 0, kBlack).paid());
    ASSERT_EQ(send(p, arrowCommand(p, card, host)), Response::RespOk);
    move(p, host, ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_EQ(card->getVanishedTargets(), 1);
    resolveCard(p, card);
    ASSERT_TRUE(in(p, ZoneNames::TABLE, card));
    undoResolve(p);
    ASSERT_TRUE(in(p, ZoneNames::STACK, card));
    EXPECT_TRUE(card->isBestowed());
    EXPECT_EQ(card->getVanishedTargets(), 1);
    // Resolving again takes the same path: the target is still lost.
    resolveCard(p, card);
    ASSERT_TRUE(in(p, ZoneNames::TABLE, card));
    EXPECT_EQ(card->getParentCard(), nullptr);
    EXPECT_FALSE(card->isBestowed());
}
