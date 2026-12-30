/** @file protection_test.cpp
 *  @brief Tests for combat slices S3 and S4: Command_DealCombatDamage to players and creatures (plan, deal, undo).
 * Scripts are made-up cards in Forge syntax.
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
    {"prored", "Name:Test Pro Red\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:Protection from red\n"},
    {"proart",
     "Name:Test Pro Artifact\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:Protection:Artifact:artifacts\n"},
    {"promulti", "Name:Test Pro Multi\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:Protection from "
                 "red\nK:Protection from green\n"},
    {"proevery",
     "Name:Test Pro Everything\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:Protection from everything\n"},
    {"prosub", "Name:Test Pro Vampire\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:Protection:Vampire:Vampires\n"},
    {"redbear", "Name:Test Red Bear\nManaCost:1 R\nTypes:Creature Bear\nPT:2/2\n"},
    {"whitebear", "Name:Test White Bear\nManaCost:1 W\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Artifact Creature Golem\nPT:3/3\n"},
    {"redbolt", "Name:Test Red Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | "
                "TgtPrompt$ Choose a creature\n"},
    {"whitebolt", "Name:Test White Bolt\nManaCost:W\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 "
                  "| TgtPrompt$ Choose a creature\n"},
    {"blade", "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:2\n"},
    // Floating Shield: an activated ability of a permanent that chose a colour.
    {"floatingshield", "Name:Test Floating Shield\nManaCost:2 W\nTypes:Enchantment Aura\nA:AB$ Protection | "
                       "Cost$ Sac<1/CARDNAME> | ValidTgts$ Creature | Gains$ ChosenColor\n"},
    // A spell with no colour choice of its own: the handler has no chosen colour to read.
    {"blindward", "Name:Test Blind Ward\nManaCost:1 W\nTypes:Instant\nA:SP$ Protection | ValidTgts$ Creature | "
                  "Gains$ ChosenColor\n"},
    // True-Name Nemesis, Runed Halo and Absolute Virtue: a chosen player, a chosen name and each opponent.
    {"nemesis", "Name:Test Nemesis\nManaCost:1 U U\nTypes:Creature Merfolk\nPT:3/1\n"
                "S:Mode$ Continuous | AddKeyword$ Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName | "
                "AffectedDefined$ Self | Description$ x\n"},
    {"halo", "Name:Test Halo\nManaCost:W W\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ You | AddKeyword$ Protection:ChosenName | Description$ x\n"},
    {"virtue", "Name:Test Virtue\nManaCost:W W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ You | AddKeyword$ Protection:Player.Opponent:each of your opponents | "
               "Description$ x\n"},
    {"sweep", "Name:Test Sweep\nManaCost:1 R\nTypes:Sorcery\n"
              "A:SP$ DamageAll | ValidCards$ Creature | ValidPlayers$ Player | NumDmg$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Pro Red",        "Test Pro Artifact", "Test Pro Multi",
                             "Test Pro Everything", "Test Pro Vampire",  "Test Red Bear",
                             "Test White Bear",     "Test Golem",        "Test Red Bolt",
                             "Test Red Bolt",       "Test Red Bolt",     "Test Red Bolt",
                             "Test White Bolt",     "Test White Bolt",   "Test White Bolt",
                             "Test White Bolt",     "Test Blade",        "Test Floating Shield",
                             "Test Blind Ward",     "White Knight",      "Black Knight",
                             "Test Nemesis",        "Test Halo",         "Test Virtue",
                             "Test Sweep",          "Test Sweep"}) {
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

class ProtectionTest : public ::testing::Test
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
        const QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
        for (const QString &rel : {QStringLiteral("w/white_knight.txt"), QStringLiteral("b/black_knight.txt")}) {
            for (const QString &base : {root, root + QStringLiteral("/forge-gui/res/cardsfolder")}) {
                QFile file(base + QStringLiteral("/") + rel);
                if (!root.isEmpty() && file.open(QIODevice::ReadOnly)) {
                    server.library.addScript(rel.toStdString().c_str(),
                                             QString::fromUtf8(file.readAll()).toStdString().c_str());
                    realCards = true;
                    break;
                }
            }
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
                            static const QMap<QString, QString> pts = {
                                {"Test Pro Red", "2/4"},        {"Test Pro Artifact", "2/4"}, {"Test Pro Multi", "2/4"},
                                {"Test Pro Everything", "2/4"}, {"Test Pro Vampire", "2/4"},  {"Test Red Bear", "2/4"},
                                {"Test White Bear", "2/4"},     {"Test Golem", "3/3"},        {"White Knight", "2/4"},
                                {"Black Knight", "2/4"},        {"Test Nemesis", "2/4"}};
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

TEST_F(ProtectionTest, DamageIsPreventedFromTheProtectedColourOnly)
{
    startGame();
    Server_Card *pro = put(players[1], "Test Pro Red");
    Server_Card *white = put(players[1], "Test White Bear");
    {
        CAST("Test Red Bolt", pro, bolt);
        resolveCard(players[0], bolt);
        EXPECT_EQ(pro->getDamage(), 0) << "protection from red: the red source's damage is prevented";
    }
    {
        CAST("Test White Bolt", pro, bolt);
        resolveCard(players[0], bolt);
        EXPECT_EQ(pro->getDamage(), 2) << "a white source still damages it";
    }
    {
        CAST("Test Red Bolt", white, bolt);
        resolveCard(players[0], bolt);
        EXPECT_EQ(white->getDamage(), 2);
    }
}

TEST_F(ProtectionTest, ASpellOfTheProtectedColourCantTarget)
{
    startGame();
    Server_Card *pro = put(players[1], "Test Pro Red");
    Server_Card *golem = put(players[1], "Test Golem");
    {
        CAST("Test Red Bolt", pro, bolt);
        EXPECT_NE(resolveCard(players[0], bolt), Response::RespOk);
    }
    {
        CAST("Test White Bolt", pro, bolt);
        EXPECT_EQ(resolveCard(players[0], bolt), Response::RespOk);
    }
    {
        CAST("Test Red Bolt", golem, bolt);
        EXPECT_EQ(resolveCard(players[0], bolt), Response::RespOk);
    }
}

TEST_F(ProtectionTest, ValidCardFormAndMultipleInstances)
{
    startGame();
    Server_Card *proArt = put(players[1], "Test Pro Artifact");
    Server_Card *multi = put(players[1], "Test Pro Multi");
    Server_Card *every = put(players[1], "Test Pro Everything");
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *golem = put(players[0], "Test Golem");
    // protection from artifacts: an equipment can't equip it
    ASSERT_EQ(activate(players[0], blade, 0), Response::RespOk);
    Server_Card *token = stackTop(players[0]);
    ASSERT_NE(token, nullptr);
    arrowTo(players[0], token, proArt);
    EXPECT_NE(resolveCard(players[0], token), Response::RespOk);
    EXPECT_EQ(blade->getParentCard(), nullptr);
    // two instances: both red and green are stopped, white is not
    {
        CAST("Test Red Bolt", multi, bolt);
        EXPECT_NE(resolveCard(players[0], bolt), Response::RespOk);
    }
    {
        CAST("Test White Bolt", multi, bolt);
        EXPECT_EQ(resolveCard(players[0], bolt), Response::RespOk);
    }
    // everything
    {
        CAST("Test White Bolt", every, bolt);
        EXPECT_NE(resolveCard(players[0], bolt), Response::RespOk);
    }
    Q_UNUSED(golem);
}

TEST_F(ProtectionTest, EquipmentAttachesToAnUnprotectedCreature)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade");
    Server_Card *bear = put(players[0], "Test White Bear");
    ASSERT_EQ(activate(players[0], blade, 0), Response::RespOk);
    Server_Card *token = stackTop(players[0]);
    arrowTo(players[0], token, bear);
    EXPECT_EQ(resolveCard(players[0], token), Response::RespOk);
    EXPECT_EQ(blade->getParentCard(), bear);
}

TEST_F(ProtectionTest, AttackerWithProtectionCantBeBlockedByThatColour)
{
    startGame();
    Server_Card *pro = put(players[0], "Test Pro Red");
    Server_Card *red = put(players[1], "Test Red Bear");
    Server_Card *white = put(players[1], "Test White Bear");
    attackAndAdvance({pro});
    GameEventStorage a;
    EXPECT_NE(block(players[1], red, 0, pro->getId(), a), Response::RespOk) << "red can't block protection from red";
    GameEventStorage b;
    EXPECT_EQ(block(players[1], white, 0, pro->getId(), b), Response::RespOk);
}

TEST_F(ProtectionTest, CombatDamageFromTheProtectedColourIsPrevented)
{
    startGame();
    Server_Card *red = put(players[0], "Test Red Bear");
    Server_Card *pro = put(players[1], "Test Pro Red");
    typePt(red, "2/4"); // both survive 2 damage, so it can be read
    typePt(pro, "2/4");
    attackAndAdvance({red});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], pro, 0, red->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(pro->getZone(), zone(players[1], ZoneNames::TABLE));
    EXPECT_EQ(pro->getDamage(), 0);
    EXPECT_EQ(red->getDamage(), 2) << "the blocker is not protected from the attacker's damage the other way";
}

TEST_F(ProtectionTest, AutomationOffEnforcesNothing)
{
    startGame(false);
    Server_Card *pro = put(players[1], "Test Pro Red");
    CAST("Test Red Bolt", pro, bolt);
    resolveCard(players[0], bolt);
    EXPECT_EQ(rules::ProtectionSpec::parse("Protection from red").present, true);
    EXPECT_EQ(protectedFrom(*server.getCardScriptLibrary(), pro, bolt), rules::Match::No);
}

TEST_F(ProtectionTest, AnActivatedProtectionAbilityReadsThePermanentChosenColor)
{
    startGame();
    Server_Card *shield = put(players[0], "Test Floating Shield");
    Server_Card *bear = put(players[0], "Test White Bear");
    ASSERT_NE(shield, nullptr);
    ASSERT_NE(bear, nullptr);
    shield->setChosenColor(QStringLiteral("Red"));
    ASSERT_EQ(activate(players[0], shield, 0), Response::RespOk);
    Server_Card *token = stackTop(players[0]);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrowTo(players[0], token, bear), Response::RespOk);
    ASSERT_EQ(resolveCard(players[0], token), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, bear->getId());
    EXPECT_TRUE(game->getEotBuffs().first().addKeywords.contains(QStringLiteral("Protection:Card.Red")))
        << game->getEotBuffs().first().addKeywords.join(QLatin1Char(',')).toStdString();

    // The granted protection is enforced: a red spell can no longer target the bear.
    CAST("Test Red Bolt", bear, bolt);
    EXPECT_NE(resolveCard(players[0], bolt), Response::RespOk);
}

TEST_F(ProtectionTest, ASpellWithNoColorChoiceIsLeftManual)
{
    startGame();
    Server_Card *bear = put(players[0], "Test White Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Test Blind Ward", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowTo(players[0], spell, bear), Response::RespOk);
    resolveCard(players[0], spell);
    EXPECT_TRUE(game->getEotBuffs().isEmpty()) << "no colour was chosen, so no protection is granted";
    EXPECT_EQ(spell->getZone()->getName(), QString::fromLatin1(ZoneNames::STACK))
        << "the spell stays for a manual resolve";
}

TEST_F(ProtectionTest, ParseShapes)
{
    using rules::ProtectionSpec;
    EXPECT_TRUE(ProtectionSpec::parse("Protection from everything").everything);
    EXPECT_TRUE(ProtectionSpec::parse("Protection from each color").eachColor);
    EXPECT_TRUE(ProtectionSpec::parse("Protection:Card.Red").present);
    EXPECT_FALSE(ProtectionSpec::parse("Protection from red and from green").present);
    EXPECT_FALSE(ProtectionSpec::parse("Flying").present);
    // A Protection line parse() can't read still counts: the answer is Unknown, never "not protected".
    const QList<ProtectionSpec> unread = ProtectionSpec::allIn({"Protection from red and from green", "Flying"});
    ASSERT_EQ(unread.size(), 1);
    EXPECT_TRUE(unread.first().unreadable);
    EXPECT_EQ(unread.first().matches(rules::CardFacts{}), rules::Match::Unknown);
}

TEST_F(ProtectionTest, TrailingExceptions)
{
    using rules::Match;
    using rules::ProtectionSpec;
    // `Protection from red.Doesn't remove ...`: the text after the period is not part of the quality.
    const ProtectionSpec fromRed = ProtectionSpec::parse("Protection from red.Doesn't remove CARDNAME");
    EXPECT_TRUE(fromRed.present);
    EXPECT_EQ(fromRed.quality, QStringLiteral("red"));
    rules::CardFacts red;
    red.colorsKnown = true;
    red.colors = {QStringLiteral("Red")};
    rules::CardFacts white;
    white.colorsKnown = true;
    white.colors = {QStringLiteral("White")};
    EXPECT_EQ(fromRed.matches(red), Match::Yes);
    EXPECT_EQ(fromRed.matches(white), Match::No);
    // `Protection:<quality>:<text>:<exception>`: a source the exception names is not stopped.
    const ProtectionSpec except = ProtectionSpec::parse("Protection:Card.Red:red:Creature");
    EXPECT_EQ(except.exceptions.size(), 1);
    rules::CardFacts redInstant;
    redInstant.colorsKnown = true;
    redInstant.colors = {QStringLiteral("Red")};
    redInstant.typesKnown = true;
    redInstant.types = {QStringLiteral("Instant")};
    EXPECT_EQ(except.matches(redInstant), Match::Yes);
    rules::CardFacts redCreature = redInstant;
    redCreature.types = {QStringLiteral("Creature")};
    EXPECT_EQ(except.matches(redCreature), Match::No);
    // The host exception only exempts the card that grants the protection; other sources keep it.
    const ProtectionSpec host = ProtectionSpec::parse("Protection:Card.Black:black:Card.CardUID_HostCardUID");
    EXPECT_TRUE(host.hostException);
    rules::CardFacts black;
    black.colorsKnown = true;
    black.colors = {QStringLiteral("Black")};
    EXPECT_EQ(host.matches(black), Match::Yes);
    black.isSource = true;
    EXPECT_EQ(host.matches(black), Match::No);
    // Benevolent Blessing: the `SBA` marker keeps the exceptions to what is attached already.
    EXPECT_FALSE(host.exceptionsAttachedOnly);
    EXPECT_TRUE(ProtectionSpec::parse("Protection:Card.Red:red:Aura:SBA").exceptionsAttachedOnly);
    // An exception the server can't read is not "no exception": a protected source is Unknown.
    const ProtectionSpec unread = ProtectionSpec::parse("Protection:Card.Red:red:Odd.Thing");
    EXPECT_TRUE(unread.exceptionUnreadable);
    EXPECT_EQ(unread.matches(redInstant), Match::Unknown);
}

/// The life total of @p player.
static int lifeOf(Server_Player *player)
{
    return player->getCounters().value(0)->getCount();
}

TEST_F(ProtectionTest, TheChosenPlayersCreatureCantBlock)
{
    startGame();
    Server_Card *nemesis = put(players[0], "Test Nemesis");
    nemesis->setChosenPlayerId(players[1]->getPlayerId());
    Server_Card *blocker = put(players[1], "Test White Bear");
    attackAndAdvance({nemesis});
    GameEventStorage ges;
    EXPECT_NE(block(players[1], blocker, 0, nemesis->getId(), ges), Response::RespOk);
}

TEST_F(ProtectionTest, AnotherPlayersCreatureCanStillBlock)
{
    startGame();
    Server_Card *nemesis = put(players[0], "Test Nemesis");
    nemesis->setChosenPlayerId(players[2]->getPlayerId());
    Server_Card *blocker = put(players[1], "Test White Bear");
    attackAndAdvance({nemesis});
    GameEventStorage ges;
    EXPECT_EQ(block(players[1], blocker, 0, nemesis->getId(), ges), Response::RespOk);
}

TEST_F(ProtectionTest, OnlyTheChosenPlayersSpellsCantTargetOrDamage)
{
    startGame();
    Server_Card *nemesis = put(players[0], "Test Nemesis");
    nemesis->setChosenPlayerId(players[1]->getPlayerId());
    Server_Card *chosenBolt = put(players[1], "Test Red Bolt", ZoneNames::STACK);
    arrowTo(players[1], chosenBolt, nemesis);
    EXPECT_NE(resolveCard(players[1], chosenBolt), Response::RespOk);
    EXPECT_EQ(nemesis->getDamage(), 0);
    // Damage that doesn't target is prevented too.
    Server_Card *chosenSweep = put(players[1], "Test Sweep", ZoneNames::STACK);
    ASSERT_EQ(resolveCard(players[1], chosenSweep), Response::RespOk);
    EXPECT_EQ(nemesis->getDamage(), 0);
    Server_Card *otherSweep = put(players[2], "Test Sweep", ZoneNames::STACK);
    ASSERT_EQ(resolveCard(players[2], otherSweep), Response::RespOk);
    EXPECT_EQ(nemesis->getDamage(), 1);
    Server_Card *otherBolt = put(players[2], "Test Red Bolt", ZoneNames::STACK);
    arrowTo(players[2], otherBolt, nemesis);
    EXPECT_EQ(resolveCard(players[2], otherBolt), Response::RespOk);
    EXPECT_EQ(nemesis->getDamage(), 3);
}

TEST_F(ProtectionTest, WithoutAChosenPlayerTheAnswerIsUnknown)
{
    startGame();
    Server_Card *nemesis = put(players[0], "Test Nemesis");
    Server_Card *bear = put(players[1], "Test White Bear");
    EXPECT_EQ(protectedFrom(*server.getCardScriptLibrary(), nemesis, bear), rules::Match::Unknown);
    nemesis->setChosenPlayerId(players[1]->getPlayerId());
    EXPECT_EQ(protectedFrom(*server.getCardScriptLibrary(), nemesis, bear), rules::Match::Yes);
}

TEST_F(ProtectionTest, APlayerProtectedFromAChosenNameTakesNoDamageFromIt)
{
    startGame();
    Server_Card *halo = put(players[0], "Test Halo");
    halo->setChosenName(QStringLiteral("Test Sweep"));
    const int own = lifeOf(players[0]);
    const int other = lifeOf(players[2]);
    Server_Card *sweep = put(players[1], "Test Sweep", ZoneNames::STACK);
    ASSERT_EQ(resolveCard(players[1], sweep), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), own);
    EXPECT_EQ(lifeOf(players[2]), other - 1) << "only the enchantment's controller is protected";
    halo->setChosenName(QStringLiteral("Test Red Bear"));
    Server_Card *second = put(players[1], "Test Sweep", ZoneNames::STACK);
    ASSERT_EQ(resolveCard(players[1], second), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), own - 1) << "a source with another name still deals damage";
}

TEST_F(ProtectionTest, CombatDamageFromTheChosenNameIsPrevented)
{
    startGame();
    Server_Card *halo = put(players[1], "Test Halo");
    halo->setChosenName(QStringLiteral("Test Red Bear"));
    Server_Card *red = put(players[0], "Test Red Bear");
    Server_Card *white = put(players[0], "Test White Bear");
    const int life = lifeOf(players[1]);
    attackAndAdvance({red, white});
    GameEventStorage b;
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[0], ges, rc), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), life - 2) << "only the white bear's damage is dealt";
}

TEST_F(ProtectionTest, APlayerProtectedFromOpponentsStillTakesTheirOwnDamage)
{
    startGame();
    put(players[0], "Test Virtue");
    const int life = lifeOf(players[0]);
    Server_Card *theirs = put(players[1], "Test Sweep", ZoneNames::STACK);
    ASSERT_EQ(resolveCard(players[1], theirs), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life);
    Server_Card *own = put(players[0], "Test Sweep", ZoneNames::STACK);
    ASSERT_EQ(resolveCard(players[0], own), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life - 1);
}

TEST_F(ProtectionTest, RealKnights)
{
    if (!realCards) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *black = put(players[0], "Black Knight");
    Server_Card *whiteK = put(players[1], "White Knight");
    ASSERT_NE(black, nullptr);
    ASSERT_NE(whiteK, nullptr);
    attackAndAdvance({black});
    GameEventStorage b;
    EXPECT_NE(block(players[1], whiteK, 0, black->getId(), b), Response::RespOk)
        << "Black Knight has protection from white, so the white White Knight can't block it";
}

} // namespace
