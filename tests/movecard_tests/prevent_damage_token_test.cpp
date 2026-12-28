/** @file prevent_damage_token_test.cpp
 *  @brief PREVENT-TOKEN: an Effect that prevents combat damage and makes that many tokens. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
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

const char *kShield =
    "Event$ DamageDone | ValidTarget$ You | PreventionEffect$ True | ReplaceWith$ Make | IsCombat$ True | "
    "ActiveZones$ Command";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"shield", "Name:Test Ink Ward\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | ReplacementEffects$ Shield\n"
               "SVar:Shield:Event$ DamageDone | ValidTarget$ You | PreventionEffect$ True | ReplaceWith$ Make | "
               "IsCombat$ True | ActiveZones$ Command\n"
               "SVar:Make:DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_blot\n"
               "SVar:X:ReplaceCount$DamageAmount\n"},
    {"fullshield", "Name:Test Full Ward\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | ReplacementEffects$ Shield\n"
                   "SVar:Shield:Event$ DamageDone | ValidTarget$ You | PreventionEffect$ True | ReplaceWith$ Make | "
                   "ActiveZones$ Command\n"
                   "SVar:Make:DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_blot\n"
                   "SVar:X:ReplaceCount$DamageAmount\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Ink Ward", "Test Full Ward", "Test Bolt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

QList<Event_CombatChanged> combatEventsOf(const GameEventStorage &ges)
{
    QList<Event_CombatChanged> result;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_CombatChanged::ext)) {
            result.append(item->getGameEvent().GetExtension(Event_CombatChanged::ext));
        }
    }
    return result;
}

constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;
constexpr int kMain2 = 9;

class PreventDamageTokenTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("w_1_1_blot", "Name:Blot Token\nTypes:Creature Blot\nPT:1/1\n");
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

    bool commanderRules = false;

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
                          .commanderRules = commanderRules,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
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
                            // The server only knows P/T from the client's card database; tests set it.
                            static const QMap<QString, QString> pts = {
                                {"Test Bear", "2/2"},    {"Test Ogre", "3/3"},     {"Test Striker", "2/2"},
                                {"Test Duelist", "3/1"}, {"Test Vampire", "2/3"},  {"Test Plague Rat", "2/2"},
                                {"Test Toxic", "1/1"},   {"Test Star", "*/2"},     {"Test Wall", "0/4"},
                                {"Test Spider", "1/3"},  {"Test Trampler", "4/4"}, {"Test Assassin", "1/1"},
                                {"Test Golem", "3/3"}};
                            moved->setPT(pts.value(name));
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode declare(Server_Player *player,
                                          const Server_Card *card,
                                          int defenderPlayer,
                                          GameEventStorage &ges,
                                          int defenderCard = -1,
                                          bool force = false,
                                          bool remove = false)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defenderPlayer);
        cmd.set_defender_card_id(defenderCard);
        cmd.set_force(force);
        cmd.set_remove(remove);
        ResponseContainer rc(0);
        return player->cmdDeclareAttacker(cmd, rc, ges);
    }

    static Response::ResponseCode confirm(Server_Player *player, GameEventStorage &ges, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    static Response::ResponseCode block(Server_Player *player,
                                        const Server_Card *card,
                                        int attackerPlayer,
                                        int attackerCard,
                                        GameEventStorage &ges,
                                        bool force = false,
                                        bool remove = false)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_attacker_player_id(attackerPlayer);
        cmd.set_attacker_card_id(attackerCard);
        cmd.set_force(force);
        cmd.set_remove(remove);
        ResponseContainer rc(0);
        return player->cmdDeclareBlocker(cmd, rc, ges);
    }

    static Response::ResponseCode
    confirmBlocks(Server_Player *player, GameEventStorage &ges, bool unconfirm = false, bool force = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        cmd.set_unconfirm(unconfirm);
        cmd.set_force(force);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    /// Declares @p attacker (player 0) at player 1, confirms the attackers and moves to declare blockers.
    void attackAndAdvance(const QList<Server_Card *> &attackers)
    {
        game->setActivePhase(kDeclareAttackers);
        for (Server_Card *card : attackers) {
            declareOk(card);
        }
        GameEventStorage ges;
        ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        ASSERT_TRUE(game->getCombat().isActive());
    }

    /// Declares @p card against player 1 and expects it to work.
    void declareOk(Server_Card *card, int defender = 1, int defenderCard = -1)
    {
        GameEventStorage ges;
        ASSERT_EQ(declare(players[0], card, defender, ges, defenderCard), Response::RespOk);
    }

    int attackCount() const
    {
        return game->getCombat().getAttacks().size();
    }
};

} // namespace

TEST(PreventDamageTokenSpec, TokenBodiesAreReadUnlessALaterLinkIsRefused)
{
    const QMap<QString, QString> svars{
        {"Make", "DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_blot"},
        {"X", "ReplaceCount$DamageAmount"},
        {"Shield", kShield},
        {"Any", QString(kShield).remove("IsCombat$ True | ")},
        {"Chain", QString(kShield).replace("Make", "More")},
        {"More", "DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_blot | SubAbility$ Heal"},
        {"Heal", "DB$ GainLife | LifeAmount$ 1"},
        {"Refused", QString(kShield).replace("Make", "Worse")},
        {"Worse", "DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_blot | SubAbility$ Drop"},
        {"Drop", "DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose"}};
    const auto supported = [&](const char *name) {
        const rules::ScriptAbility link =
            rules::ScriptAbility::parse(QStringLiteral("DB$ Effect | ReplacementEffects$ ") + name);
        return rules::EffectStaticSpec::parse(link, svars).supported();
    };
    EXPECT_TRUE(supported("Shield"));
    // All damage, not only combat damage, since #2844. AllDamageIsPreventedAndMakesTokens checks what it does.
    EXPECT_TRUE(supported("Any"));
    // A link after the token is read when a damage body can run it.
    EXPECT_TRUE(supported("Chain"));
    EXPECT_FALSE(supported("Refused"));
}

TEST_F(PreventDamageTokenTest, PreventsTheDamageMakesThatManyTokensAndUndoes)
{
    startGame();
    Server_Card *first = put(players[0], "Test Bear");
    Server_Card *second = put(players[0], "Test Bear");
    Server_Card *ward = put(players[1], "Test Ink Ward", ZoneNames::STACK);
    GameEventStorage r;
    Command_ResolveCard resolve;
    resolve.set_card_id(ward->getId());
    ResponseContainer rrc(0);
    ASSERT_EQ(players[1]->cmdResolveCard(resolve, rrc, r), Response::RespOk);
    attackAndAdvance({first, second});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);

    Command_DealCombatDamage deal;
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 4);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().size() == 2);

    Command_UndoResolve undo;
    GameEventStorage u;
    ResponseContainer urc(0);
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, urc, u), Response::RespOk);
    EXPECT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(PreventDamageTokenTest, AllDamageIsPreventedAndMakesTokens)
{
    startGame();
    Server_Card *first = put(players[0], "Test Bear");
    Server_Card *ward = put(players[1], "Test Full Ward", ZoneNames::STACK);
    const auto resolve = [&](Server_Player *player, const Server_Card *card) {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        GameEventStorage ges;
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    };
    const auto undo = [&] {
        GameEventStorage ges;
        ResponseContainer rc(0);
        return players[0]->cmdUndoResolve(Command_UndoResolve(), rc, ges);
    };
    const auto tokens = [&] { return zone(players[1], ZoneNames::TABLE)->getCards().size(); };
    ASSERT_EQ(resolve(players[1], ward), Response::RespOk);

    // Damage from a spell.
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(0);
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(bolt->getId());
    arrow.set_target_player_id(1);
    GameEventStorage a;
    ResponseContainer arc(0);
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, arc, a), Response::RespOk);
    ASSERT_EQ(resolve(players[0], bolt), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(tokens(), 3);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(tokens(), 0);

    // Combat damage.
    attackAndAdvance({first});
    GameEventStorage c;
    ASSERT_EQ(confirmBlocks(players[1], c), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(tokens(), 2);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(tokens(), 0);
}
