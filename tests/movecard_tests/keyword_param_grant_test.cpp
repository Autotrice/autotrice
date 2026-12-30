/** @file keyword_param_grant_test.cpp
 *  @brief GRANT-PARAM-KEYWORDS: parameterised keywords a static grants (protection, ward, landwalk) act as printed
 * ones. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "player_edit_helpers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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
#include <libcockatrice/rules/protection_spec.h>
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
    {"redbear", "Name:Test Red Bear\nManaCost:1 R\nTypes:Creature Bear\nPT:2/2\n"},
    {"whitebear", "Name:Test White Bear\nManaCost:1 W\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Artifact Creature Golem\nPT:3/3\n"},
    {"redbolt", "Name:Test Red Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | "
                "TgtPrompt$ Choose a creature\n"},
    {"whitebolt", "Name:Test White Bolt\nManaCost:W\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 "
                  "| TgtPrompt$ Choose a creature\n"},
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Ward:2\n"},
    {"lifewarden", "Name:Test Life Warden\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Ward:PayLife<2>\n"},
    {"redguard", "Name:Test Red Guard\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature.YouCtrl "
                 "| AddKeyword$ Protection from red\n"},
    {"artguard", "Name:Test Artifact Guard\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
                 "Creature.YouCtrl | AddKeyword$ Protection:Artifact:artifacts\n"},
    {"everyguard", "Name:Test Everything Guard\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
                   "Creature.YouCtrl | AddKeyword$ Protection from everything\n"},
    {"eachguard", "Name:Test Each Guard\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
                  "Creature.YouCtrl | AddKeyword$ Protection from each color\n"},
    {"chosenguard", "Name:Test Chosen Guard\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
                    "Creature.YouCtrl | AddKeyword$ Protection:Card.ChosenColor:chosenColor\n"},
    {"oppguard", "Name:Test Opp Guard\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature.OppCtrl "
                 "| AddKeyword$ Protection from white\n"},
    {"gatedguard", "Name:Test Gated Guard\nManaCost:2\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Creature.YouCtrl "
                   "| AddKeyword$ Protection from red | IsPresent$ Card.Self+untapped\n"},
    {"walkguard", "Name:Test Walk Guard\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
                  "Creature.YouCtrl | AddKeyword$ Landwalk:Forest\n"},
    {"wardguard", "Name:Test Ward Guard\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
                  "Creature.YouCtrl | AddKeyword$ Ward:2\n"},
    {"lifeguard", "Name:Test Life Guard\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
                  "Creature.YouCtrl | AddKeyword$ Ward:PayLife<2>\n"},
    {"blank", "Name:Test Blank\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature | "
              "RemoveAllAbilities$ True\n"},
    {"dragonguard", "Name:Test Dragon Guard\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
     "Creature.YouCtrl | AddKeyword$ Protection from red | IsPresent$ Dragon.YouCtrl\n"},
    {"flyergate", "Name:Test Flyer Gate\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
     "Creature.YouCtrl | AddKeyword$ Protection from red | IsPresent$ Creature.withFlying+YouCtrl\n"},
    {"wings", "Name:Test Wings\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
     "Creature.White | AddKeyword$ Flying\n"},
    {"strikewings", "Name:Test Strike Wings\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
     "Creature.withVigilance | AddKeyword$ Flying\n"},
    {"flyerguard", "Name:Test Flyer Guard\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
     "Creature.withFlying | AddKeyword$ Protection from red\n"},
    {"walkerguard", "Name:Test Walker Guard\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
     "Creature.withoutFlying | AddKeyword$ Protection from red\n"},
    {"striker", "Name:Test Striker\nManaCost:1 W\nTypes:Creature Bear\nPT:2/2\nK:Vigilance\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

const char *kNames[] = {"Test Red Bear",    "Test White Bear",   "Test Golem",          "Test Warden",
                        "Test Life Warden", "Test Red Guard",    "Test Artifact Guard", "Test Everything Guard",
                        "Test Each Guard",  "Test Chosen Guard", "Test Chosen Guard",   "Test Opp Guard",
                        "Test Gated Guard", "Test Walk Guard",   "Test Ward Guard",     "Test Life Guard",
                        "Test Blank",       "Test Dragon Guard", "Test Flyer Gate",     "Test Wings",
                        "Test Strike Wings", "Test Flyer Guard", "Test Walker Guard",   "Test Striker",
                        "Test No Script"};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : kNames) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Red Bolt", "main");
        deck.addCard("Test White Bolt", "main");
        deck.addCard("Test Red Bear", "main");
        deck.addCard("Test White Bear", "main");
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

class ParamGrantTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    bool realCards = false;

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
                            static const QMap<QString, QString> pts = {{"Test Red Bear", "2/4"},
                                                                       {"Test White Bear", "2/4"},
                                                                       {"Test Golem", "3/3"},
                                                                       {"Test Warden", "2/4"},
                                                                       {"Test Life Warden", "2/4"}};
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

static Response::ResponseCode dealRaw(Server_Player *player,
                                      GameEventStorage &ges,
                                      ResponseContainer &rc,
                                      bool preview = false,
                                      const QList<CombatAssignment> &assignments = {})
{
    Command_DealCombatDamage cmd;
    cmd.set_preview(preview);
    for (const CombatAssignment &a : assignments) {
        cmd.add_assignments()->CopyFrom(a);
    }
    return player->cmdDealCombatDamage(cmd, rc, ges);
}

CombatAssignment
assignment(int sourcePlayer, int sourceCard, int targetPlayer, int amount, bool poison = false, bool lifelink = false)
{
    CombatAssignment a;
    a.set_source_player_id(sourcePlayer);
    a.set_source_card_id(sourceCard);
    a.set_target_player_id(targetPlayer);
    a.set_amount(amount);
    a.set_poison(poison);
    a.set_lifelink(lifelink);
    return a;
}

static Response::ResponseCode arrowTo(Server_Player *player, const Server_Card *spell, const Server_Card *card)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(card->getZone()->getName().toStdString());
    cmd.set_target_card_id(card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdCreateArrow(cmd, rc, ges);
}

static Response::ResponseCode resolveCard(Server_Player *player, const Server_Card *card)
{
    Command_ResolveCard cmd;
    cmd.set_card_id(card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdResolveCard(cmd, rc, ges);
}

static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index)
{
    Command_ActivateAbility cmd;
    cmd.set_card_id(card->getId());
    cmd.set_ability_index(index);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdActivateAbility(cmd, rc, ges);
}

static Server_Card *stackTop(Server_Player *player)
{
    const QList<Server_Card *> cards = player->getZones().value(ZoneNames::STACK)->getCards();
    return cards.isEmpty() ? nullptr : cards.last();
}

/// Player 0 casts @p bolt (a spell they own, moved to their stack) at @p target and tries to resolve it.
#define CAST(boltName, target, out)                                                                                    \
    Server_Card *out = put(players[0], boltName, ZoneNames::STACK);                                                    \
    ASSERT_NE(out, nullptr);                                                                                           \
    arrowTo(players[0], out, target)

#define CAST_BY(who, boltName, target, out)                                                                            \
    Server_Card *out = put(who, boltName, ZoneNames::STACK);                                                           \
    ASSERT_NE(out, nullptr);                                                                                           \
    arrowTo(who, out, target)

static Response::ResponseCode sendCmd(Server_Game *game, Server_Player *player, const GameCommand &command)
{
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
    ges.sendToGame(game);
    return response;
}

static Response::ResponseCode arrowCmd(Server_Game *game, Server_Player *from, Server_Card *source, Server_Card *target)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
    cmd->set_start_player_id(from->getPlayerId());
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->set_start_card_id(source->getId());
    cmd->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_target_card_id(target->getId());
    return sendCmd(game, from, command);
}

static Response::ResponseCode resolveCmd(Server_Game *game, Server_Player *player, Server_Card *card)
{
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
    return sendCmd(game, player, command);
}

static QList<Server_Card *> offersOf(Server_Player *player)
{
    QList<Server_Card *> result;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            result.append(card);
        }
    }
    return result;
}

static bool hasKeyword(const QStringList &keywords, const QString &prefix)
{
    for (const QString &keyword : keywords) {
        if (keyword.startsWith(prefix)) {
            return true;
        }
    }
    return false;
}

#define LIB (*server.getCardScriptLibrary())

TEST_F(ParamGrantTest, GrantedColourProtectionStopsTargetingAndDamageAndEnds)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Red Guard");
    Server_Card *white = put(players[1], "Test White Bear");
    Server_Card *theirs = put(players[0], "Test Red Bear");
    EXPECT_TRUE(combatKeywordsOf(LIB, white).contains(QStringLiteral("Protection from red")));
    EXPECT_FALSE(hasKeyword(combatKeywordsOf(LIB, theirs), QStringLiteral("Protection")))
        << "YouCtrl: only the grantor's";
    {
        CAST_BY(players[0], "Test Red Bolt", white, bolt);
        EXPECT_NE(resolveCard(players[0], bolt), Response::RespOk) << "protection from red: can't be targeted";
    }
    {
        CAST_BY(players[0], "Test White Bolt", white, bolt);
        EXPECT_EQ(resolveCard(players[0], bolt), Response::RespOk);
        EXPECT_EQ(white->getDamage(), 2);
    }
    // The grant ends at once when its source leaves.
    CardToMove move;
    move.set_card_id(guard->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_FALSE(hasKeyword(combatKeywordsOf(LIB, white), QStringLiteral("Protection")));
    CAST_BY(players[0], "Test Red Bolt", white, bolt2);
    EXPECT_EQ(resolveCard(players[0], bolt2), Response::RespOk);
}

TEST_F(ParamGrantTest, GrantedProtectionPreventsCombatDamageAndBlocks)
{
    startGame();
    put(players[1], "Test Red Guard");
    Server_Card *white = put(players[1], "Test White Bear");
    Server_Card *red = put(players[0], "Test Red Bear");
    typePt(red, "2/4"); // both survive 2 damage, so it can be read
    typePt(white, "2/4");
    attackAndAdvance({red});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], white, 0, red->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(white->getZone(), zone(players[1], ZoneNames::TABLE));
    EXPECT_EQ(white->getDamage(), 0) << "the granted protection prevents the red creature's combat damage";
    EXPECT_EQ(red->getDamage(), 2);
}

TEST_F(ParamGrantTest, ProtectedAttackerCantBeBlockedByTheQuality)
{
    startGame();
    put(players[0], "Test Artifact Guard");
    Server_Card *attacker = put(players[0], "Test White Bear");
    Server_Card *golem = put(players[1], "Test Golem");
    Server_Card *red = put(players[1], "Test Red Bear");
    attackAndAdvance({attacker});
    GameEventStorage a;
    EXPECT_NE(block(players[1], golem, 0, attacker->getId(), a), Response::RespOk) << "protection from artifacts";
    GameEventStorage b;
    EXPECT_EQ(block(players[1], red, 0, attacker->getId(), b), Response::RespOk);
}

TEST_F(ParamGrantTest, EverythingAndEachColor)
{
    startGame();
    put(players[1], "Test Everything Guard");
    Server_Card *bear = put(players[1], "Test White Bear");
    Server_Card *red = put(players[0], "Test Red Bear");
    Server_Card *golem = put(players[0], "Test Golem");
    EXPECT_EQ(protectedFrom(LIB, bear, red), rules::Match::Yes);
    EXPECT_EQ(protectedFrom(LIB, bear, golem), rules::Match::Yes);
}

TEST_F(ParamGrantTest, EachColorSparesColourlessSources)
{
    startGame();
    put(players[1], "Test Each Guard");
    Server_Card *bear = put(players[1], "Test White Bear");
    Server_Card *red = put(players[0], "Test Red Bear");
    Server_Card *golem = put(players[0], "Test Golem");
    EXPECT_EQ(protectedFrom(LIB, bear, red), rules::Match::Yes);
    EXPECT_EQ(protectedFrom(LIB, bear, golem), rules::Match::No);
}

TEST_F(ParamGrantTest, ChosenColourIsTheGrantorsOwnAndLive)
{
    startGame();
    Server_Card *guard0 = put(players[0], "Test Chosen Guard");
    Server_Card *guard1 = put(players[1], "Test Chosen Guard");
    put(players[2], "Test Chosen Guard"); // chose nothing
    guard0->setChosenColor(QStringLiteral("Red"));
    guard1->setChosenColor(QStringLiteral("White"));
    Server_Card *bear0 = put(players[0], "Test White Bear");
    Server_Card *bear1 = put(players[1], "Test White Bear");
    Server_Card *bear2 = put(players[2], "Test White Bear");
    Server_Card *redBolt = put(players[2], "Test Red Bolt", ZoneNames::STACK);
    Server_Card *whiteBolt = put(players[2], "Test White Bolt", ZoneNames::STACK);
    EXPECT_EQ(protectedFrom(LIB, bear0, redBolt), rules::Match::Yes);
    EXPECT_EQ(protectedFrom(LIB, bear0, whiteBolt), rules::Match::No);
    EXPECT_EQ(protectedFrom(LIB, bear1, redBolt), rules::Match::No) << "the other copy chose white";
    EXPECT_EQ(protectedFrom(LIB, bear1, whiteBolt), rules::Match::Yes);
    EXPECT_EQ(protectedFrom(LIB, bear2, redBolt), rules::Match::Unknown) << "no colour chosen: left to the players";
    EXPECT_EQ(protectedFrom(LIB, bear2, whiteBolt), rules::Match::Unknown);
    guard0->setChosenColor(QStringLiteral("Green"));
    EXPECT_EQ(protectedFrom(LIB, bear0, redBolt), rules::Match::No) << "read live";
}

TEST_F(ParamGrantTest, OpponentsOfTheGrantorGetItInAThreePlayerGame)
{
    startGame();
    put(players[1], "Test Opp Guard");
    Server_Card *bear0 = put(players[0], "Test Red Bear");
    Server_Card *bear1 = put(players[1], "Test Red Bear");
    Server_Card *bear2 = put(players[2], "Test Red Bear");
    EXPECT_TRUE(combatKeywordsOf(LIB, bear0).contains(QStringLiteral("Protection from white")));
    EXPECT_TRUE(combatKeywordsOf(LIB, bear2).contains(QStringLiteral("Protection from white")));
    EXPECT_FALSE(hasKeyword(combatKeywordsOf(LIB, bear1), QStringLiteral("Protection")));
}

TEST_F(ParamGrantTest, GateStopsTheGrant)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Gated Guard");
    Server_Card *bear = put(players[1], "Test White Bear");
    EXPECT_TRUE(combatKeywordsOf(LIB, bear).contains(QStringLiteral("Protection from red")));
    guard->setTapped(true);
    EXPECT_FALSE(hasKeyword(combatKeywordsOf(LIB, bear), QStringLiteral("Protection"))) << "IsPresent$ untapped fails";
    guard->setTapped(false);
    EXPECT_TRUE(combatKeywordsOf(LIB, bear).contains(QStringLiteral("Protection from red")));
}

TEST_F(ParamGrantTest, UndecidableGateIsNeverAConfidentNo)
{
    startGame();
    put(players[1], "Test Dragon Guard");
    Server_Card *bear1 = put(players[1], "Test White Bear");
    Server_Card *bear2 = put(players[2], "Test White Bear");
    Server_Card *redBolt = put(players[0], "Test Red Bolt", ZoneNames::STACK);
    EXPECT_EQ(protectedFrom(LIB, bear1, redBolt), rules::Match::No) << "no Dragon: the gate fails";
    put(players[1], "Test No Script"); // a card without a script may be a Dragon
    EXPECT_EQ(protectedFrom(LIB, bear1, redBolt), rules::Match::Unknown);
    EXPECT_EQ(protectedFrom(LIB, bear2, redBolt), rules::Match::No) << "another player's creature is out of reach";
}

TEST_F(ParamGrantTest, GateReadingAGrantedKeywordIsNeverAConfidentNo)
{
    startGame();
    put(players[1], "Test Flyer Gate");
    Server_Card *bear1 = put(players[1], "Test White Bear");
    Server_Card *bear2 = put(players[2], "Test White Bear");
    Server_Card *redBolt = put(players[0], "Test Red Bolt", ZoneNames::STACK);
    EXPECT_EQ(protectedFrom(LIB, bear1, redBolt), rules::Match::No) << "nothing flies";
    put(players[1], "Test Wings"); // gives the flying the gate counts
    EXPECT_EQ(protectedFrom(LIB, bear1, redBolt), rules::Match::Unknown);
    EXPECT_EQ(protectedFrom(LIB, bear2, redBolt), rules::Match::No);
}

TEST_F(ParamGrantTest, GrantsThatDependOnEachOtherAreNeitherAConfidentYesNorNo)
{
    for (const char *guard : {"Test Flyer Guard", "Test Walker Guard"}) {
        startGame();
        put(players[1], guard);
        Server_Card *striker = put(players[1], "Test Striker");
        Server_Card *bear = put(players[2], "Test White Bear");
        Server_Card *redBolt = put(players[0], "Test Red Bolt", ZoneNames::STACK);
        const bool walkers = QString(guard).contains(QStringLiteral("Walker"));
        const rules::Match plain = walkers ? rules::Match::Yes : rules::Match::No;
        EXPECT_EQ(protectedFrom(LIB, striker, redBolt), plain) << guard;
        put(players[0], "Test Strike Wings"); // gives the striker, and only it, the flying the guard reads
        EXPECT_EQ(protectedFrom(LIB, striker, redBolt), rules::Match::Unknown) << guard;
        EXPECT_EQ(protectedFrom(LIB, bear, redBolt), plain) << guard << ": the bear never flies";
        delete game;
        game = nullptr;
    }
}

TEST_F(ParamGrantTest, LoseAllAbilitiesAndAGrantAreNeverAConfidentNo)
{
    for (const bool blankFirst : {true, false}) {
        startGame();
        Server_Card *blank = nullptr;
        Server_Card *guard = nullptr;
        if (blankFirst) {
            blank = put(players[1], "Test Blank");
            guard = put(players[1], "Test Red Guard");
        } else {
            guard = put(players[1], "Test Red Guard");
            blank = put(players[1], "Test Blank");
        }
        Server_Card *bear = put(players[1], "Test White Bear");
        Server_Card *redBolt = put(players[0], "Test Red Bolt", ZoneNames::STACK);
        Server_Card *whiteBolt = put(players[0], "Test White Bolt", ZoneNames::STACK);
        // PR 5: Layer 6 grants strictly later than RemoveAllAbilities$ True survive; earlier ones are lost.
        EXPECT_EQ(protectedFrom(LIB, bear, redBolt), blankFirst ? rules::Match::Yes : rules::Match::No)
            << "blankFirst=" << blankFirst;
        EXPECT_EQ(protectedFrom(LIB, bear, whiteBolt), rules::Match::No);

        // When their timestamps tie, whether Protection survives is undecidable (Unknown).
        blank->setTimestamp(500);
        guard->setTimestamp(500);
        EXPECT_EQ(protectedFrom(LIB, bear, redBolt), rules::Match::Unknown);
        EXPECT_EQ(protectedFrom(LIB, bear, whiteBolt), rules::Match::Unknown);
        delete game;
        game = nullptr;
    }
}

TEST_F(ParamGrantTest, FaceDownPermanentsLeakNothing)
{
    startGame();
    put(players[1], "Test Red Guard");
    Server_Card *bear = put(players[1], "Test White Bear");
    bear->setFaceDown(true);
    EXPECT_TRUE(combatKeywordsOf(LIB, bear).isEmpty());
    Server_Card *red = put(players[0], "Test Red Bear");
    EXPECT_EQ(protectedFrom(LIB, bear, red), rules::Match::No);
}

TEST_F(ParamGrantTest, AutomationOffReadsNoGrant)
{
    startGame(false);
    put(players[1], "Test Red Guard");
    Server_Card *bear = put(players[1], "Test White Bear");
    Server_Card *red = put(players[0], "Test Red Bear");
    EXPECT_FALSE(hasKeyword(combatKeywordsOf(LIB, bear), QStringLiteral("Protection")));
    EXPECT_EQ(protectedFrom(LIB, bear, red), rules::Match::No);
}

TEST_F(ParamGrantTest, GrantedLandwalkMakesTheAttackerUnblockableWhileTheGrantLasts)
{
    startGame();
    Server_Card *guard = put(players[0], "Test Walk Guard");
    Server_Card *attacker = put(players[0], "Test White Bear");
    put(players[1], "Forest");
    Server_Card *blocker1 = put(players[1], "Test Red Bear");
    Server_Card *blocker2 = put(players[2], "Test Red Bear");
    EXPECT_TRUE(combatKeywordsOf(LIB, attacker).contains(QStringLiteral("Landwalk:Forest")));
    game->setActivePhase(kDeclareAttackers);
    declareOk(attacker, 1);
    GameEventStorage ges;
    ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    GameEventStorage a;
    EXPECT_NE(block(players[1], blocker1, 0, attacker->getId(), a), Response::RespOk)
        << "the defender controls a Forest: forestwalk can't be blocked";
    // The grant ends when its source leaves, and the block is then legal.
    CardToMove move;
    move.set_card_id(guard->getId());
    GameEventStorage mv;
    ASSERT_EQ(
        players[0]->moveCard(mv, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0),
        Response::RespOk);
    GameEventStorage b;
    EXPECT_EQ(block(players[1], blocker1, 0, attacker->getId(), b), Response::RespOk);
    Q_UNUSED(blocker2);
}

TEST_F(ParamGrantTest, GrantedLandwalkIsInertWithoutTheLandType)
{
    startGame();
    put(players[0], "Test Walk Guard");
    Server_Card *attacker = put(players[0], "Test White Bear");
    put(players[1], "Forest");
    Server_Card *blocker2 = put(players[2], "Test Red Bear");
    game->setActivePhase(kDeclareAttackers);
    declareOk(attacker, 2);
    GameEventStorage ges;
    ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    GameEventStorage a;
    EXPECT_EQ(block(players[2], blocker2, 0, attacker->getId(), a), Response::RespOk)
        << "player 2 controls no Forest (player 1 does)";
}

TEST_F(ParamGrantTest, GrantedWardAsksTheTargetersControllerForItsCost)
{
    startGame();
    put(players[1], "Test Ward Guard");
    Server_Card *bear = put(players[1], "Test Red Bear");
    EXPECT_TRUE(combatKeywordsOf(LIB, bear).contains(QStringLiteral("Ward:2")));
    Server_Card *bolt = put(players[0], "Test Red Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(game, players[0], bolt, bear), Response::RespOk);
    ASSERT_EQ(offersOf(players[1]).size(), 1) << "the granted Ward trigger is offered to the permanent's controller";
    ASSERT_EQ(resolveCmd(game, players[1], offersOf(players[1])[0]), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId()) << "the targeting spell's controller pays";
}

TEST_F(ParamGrantTest, PrintedAndGrantedWardBothTriggerSeparately)
{
    startGame();
    put(players[1], "Test Life Guard");
    Server_Card *warden = put(players[1], "Test Warden"); // printed Ward:2, granted Ward:PayLife<2>
    Server_Card *bolt = put(players[0], "Test Red Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(game, players[0], bolt, warden), Response::RespOk);
    EXPECT_EQ(offersOf(players[1]).size(), 2) << "each instance of ward triggers separately (CR 702.21)";
}

TEST_F(ParamGrantTest, GrantedPayLifeWardActsLikeThePrintedOne)
{
    startGame();
    put(players[1], "Test Life Guard");
    Server_Card *granted = put(players[1], "Test Red Bear");
    Server_Card *printed = put(players[1], "Test Life Warden");
    int offered[2] = {};
    Response::ResponseCode resolved[2] = {};
    int i = 0;
    for (Server_Card *target : {granted, printed}) {
        Server_Card *bolt = put(players[0], "Test Red Bolt", ZoneNames::STACK);
        ASSERT_EQ(arrowCmd(game, players[0], bolt, target), Response::RespOk);
        QList<Server_Card *> offers = offersOf(players[1]);
        offered[i] = offers.size();
        ASSERT_FALSE(offers.isEmpty());
        resolved[i] = resolveCmd(game, players[1], offers.last());
        ++i;
    }
    EXPECT_GE(offered[0], 1);
    EXPECT_EQ(resolved[0], resolved[1]) << "the granted keyword goes the same way as the printed one";
}

} // namespace
