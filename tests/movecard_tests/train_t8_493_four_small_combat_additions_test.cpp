/** @file t8_493_four_small_combat_additions_test.cpp
 *  @brief t8-493: four small combat additions - the players a Mode$ Attacks declaration attacked, RemoveFromCombat
 *         remembering what it removed (and a delayed trigger carrying it), AttackVigilance skipping the tap, and
 *         BeenDealtCombatDamageSinceLastTurn. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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

const char *kScripts[][2] = {
    // Melee-shaped: X is the number of players attacked this combat.
    {"melee", "Name:Test Melee\nManaCost:1 R\nTypes:Creature Human Warrior\nPT:1/1\n"
              "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigDraw | TriggerDescription$ Whenever CARDNAME "
              "attacks, draw a card for each player attacked this combat.\n"
              "SVar:TrigDraw:DB$ Draw | NumCards$ X\n"
              "SVar:X:TriggeredPlayersDefenders$Amount\n"},
    {"walker", "Name:Test Walker\nTypes:Planeswalker Jace\nLoyalty:3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Johan-shaped: the static is hosted by an Effect whose source stays untapped.
    {"standard", "Name:Test Standard\nManaCost:2 W\nTypes:Artifact\n"
                 "S:Mode$ AttackVigilance | ValidCard$ Creature.YouCtrl | IsPresent$ Card.Self+untapped\n"},
    // Illusionist's Gambit-shaped: remember what was removed, untap it, and carry it into a delayed trigger.
    {"gambit", "Name:Test Gambit\nManaCost:2 U\nTypes:Instant\n"
               "A:SP$ RemoveFromCombat | Defined$ Valid Creature.attacking | RememberRemovedFromCombat$ True | "
               "SubAbility$ DBUntap\n"
               "SVar:DBUntap:DB$ Untap | Defined$ Remembered | SubAbility$ DBDelayed\n"
               "SVar:DBDelayed:DB$ DelayedTrigger | Mode$ Phase | Phase$ BeginCombat | Execute$ DBEffect | Static$ "
               "True\n"
               "SVar:DBEffect:DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ STCantAttack | SubAbility$ "
               "DBCleanup | Duration$ UntilEndOfCombat\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
               "SVar:STCantAttack:Mode$ CantAttack | ValidCard$ Creature.IsRemembered\n"},
    // Marchesa-shaped: the upkeep trigger is gated on combat damage since the controller's last turn.
    {"monarch", "Name:Test Monarch\nManaCost:1 B\nTypes:Creature Human Noble\nPT:1/1\n"
                "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | CheckSVar$ X | SVarCompare$ EQ0 | Execute$ "
                "TrigDraw | TriggerDescription$ At the beginning of your upkeep, if you haven't been dealt combat "
                "damage since your last turn, draw a card.\n"
                "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"
                "SVar:X:PlayerCountPropertyYou$BeenDealtCombatDamageSinceLastTurn\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Melee", "Test Bear", "Test Standard", "Test Gambit", "Test Monarch", "Test Walker"}) {
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kUpkeep = 1;
constexpr int kBeginCombat = combat::FIRST_PHASE - 1;
constexpr int kDeclareAttackers = combat::DECLARE_ATTACKERS_PHASE;
constexpr int kDeclareBlockers = combat::DECLARE_BLOCKERS_PHASE;

class FourCombatAdditionsTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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
    }

    /// Moves the first card called @p name from the library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *zone = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(i); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone, 0, 0), Response::RespOk);
            return zone->getCards().last();
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static int offersOn(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    static Server_Card *firstOffer(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static int handSize(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::HAND)->getCards().size();
    }

    /// Declares @p card against the player @p defender or their permanent @p defenderCardId and confirms.
    void declareAttack(Server_Player *who, Server_Card *card, int defender, int defenderCardId = -1)
    {
        game->setActivePhase(kDeclareAttackers);
        Command_DeclareAttacker declareCmd;
        declareCmd.set_card_id(card->getId());
        declareCmd.set_defender_player_id(defender);
        declareCmd.set_defender_card_id(defenderCardId);
        GameEventStorage ges;
        EXPECT_EQ(who->cmdDeclareAttacker(declareCmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        Command_ConfirmCombat confirmCmd;
        confirmCmd.set_step(Command_ConfirmCombat::ATTACKERS);
        confirmCmd.set_unconfirm(false);
        GameEventStorage confirmed;
        EXPECT_EQ(who->cmdConfirmCombat(confirmCmd, rc, confirmed), Response::RespOk);
        confirmed.sendToGame(game);
    }
};

} // namespace

TEST_F(FourCombatAdditionsTest, SupportCheck)
{
    using rules::ScriptAbility;
    // RemoveFromCombat | RememberRemovedFromCombat$ True is read.
    EXPECT_EQ(rules::checkAbilityLink(ScriptAbility::parse(
                  "DB$ RemoveFromCombat | Defined$ Valid Creature.attacking | RememberRemovedFromCombat$ True")),
              QStringList{});
    EXPECT_FALSE(
        rules::checkAbilityLink(ScriptAbility::parse("DB$ RemoveFromCombat | Defined$ Valid Creature.attacking | "
                                                     "RememberRemovedFromCombat$ Bogus"))
            .isEmpty());
    // AttackVigilance is a static the server reads, also when an Effect hosts it (Johan's shape).
    {
        const auto lookup = server.library.find("Test Standard");
        ASSERT_TRUE(lookup);
        const rules::CardFace &face = lookup.script->faces[lookup.face];
        ASSERT_EQ(face.statics.size(), 1);
        EXPECT_EQ(rules::checkStaticLine(face, face.statics[0]), QStringList{});
        rules::CardFace host;
        host.name = QStringLiteral("Test Johan");
        host.svars = {{QStringLiteral("STVigilance"),
                       QStringLiteral("Mode$ AttackVigilance | ValidCard$ Creature.YouCtrl | IsPresent$ "
                                      "Card.EffectSource+untapped")}};
        EXPECT_EQ(rules::checkAbilityChain(host, ScriptAbility::parse("DB$ Effect | StaticAbilities$ STVigilance")),
                  QStringList{});
    }
    // The Attacks trigger reads the defenders count.
    for (const char *name : {"Test Melee", "Test Monarch"}) {
        const auto lookup = server.library.find(name);
        ASSERT_TRUE(lookup) << name;
        const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
        ASSERT_FALSE(support.abilities.isEmpty()) << name;
        for (const rules::AbilitySupport &ability : support.abilities) {
            EXPECT_TRUE(ability.supported)
                << name << " " << ability.source.toStdString() << ": " << ability.reasons.join(",").toStdString();
        }
    }
}

TEST_F(FourCombatAdditionsTest, MeleeCountsThePlayersAttacked)
{
    startGame();
    Server_Card *melee = put(players[0], "Test Melee");
    ASSERT_NE(melee, nullptr);
    const int handBefore = handSize(players[0]);
    declareAttack(players[0], melee, players[1]->getPlayerId());
    Server_Card *offer = firstOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(offer->getOfferedEventOpponentsAttacked(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), handBefore + 1);
}

TEST_F(FourCombatAdditionsTest, MeleeCountsAPlaneswalkerForItsController)
{
    startGame();
    Server_Card *melee = put(players[0], "Test Melee");
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_TRUE(melee && walker);
    declareAttack(players[0], melee, players[1]->getPlayerId(), walker->getId());
    Server_Card *offer = firstOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(offer->getOfferedEventOpponentsAttacked(), 0)
        << "attacking a planeswalker does not count as attacking an opponent for melee";
}

TEST_F(FourCombatAdditionsTest, AttackVigilanceSkipsTheTapWhileItsSourceIsUntapped)
{
    startGame();
    Server_Card *standard = put(players[0], "Test Standard");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(standard && bear);
    declareAttack(players[0], bear, players[1]->getPlayerId());
    EXPECT_FALSE(bear->getTapped()) << "attacking doesn't tap while the static's source is untapped";
}

TEST_F(FourCombatAdditionsTest, AttackVigilanceDoesNothingWhileItsSourceIsTapped)
{
    startGame();
    Server_Card *standard = put(players[0], "Test Standard");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(standard && bear);
    standard->setTapped(true);
    declareAttack(players[0], bear, players[1]->getPlayerId());
    EXPECT_TRUE(bear->getTapped()) << "the IsPresent gate fails, so the ordinary tap happens";
}

TEST_F(FourCombatAdditionsTest, RemoveFromCombatRemembersAndUntaps)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *gambit = put(players[0], "Test Gambit", ZoneNames::STACK);
    ASSERT_TRUE(bear && gambit);
    declareAttack(players[0], bear, players[1]->getPlayerId());
    ASSERT_TRUE(bear->getTapped());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], gambit, ges), Response::RespOk);
    EXPECT_FALSE(bear->getTapped()) << "the remembered creatures are untapped";
    EXPECT_TRUE(game->getCombat().getAttacks().isEmpty()) << "removed from combat";
    bool delayedCarries = false;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (!entry.delayed) {
            continue;
        }
        for (const RememberedObject &object : entry.remembered) {
            delayedCarries = delayedCarries || object.card == bear;
        }
    }
    EXPECT_TRUE(delayedCarries) << "the delayed trigger carries the resolve's remembered card";
}

TEST_F(FourCombatAdditionsTest, DelayedTriggerSeedsItsEffectWithTheRememberedCard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *gambit = put(players[0], "Test Gambit", ZoneNames::STACK);
    ASSERT_TRUE(bear && gambit);
    declareAttack(players[0], bear, players[1]->getPlayerId());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], gambit, ges), Response::RespOk);
    ASSERT_EQ(offersOn(players[0]), 0);
    // A new turn: each phase is offered once per turn, and this turn's beginning of combat is behind us.
    const auto delayedCount = [&] {
        int n = 0;
        for (const EffectStatic &entry : game->getEffectStatics()) {
            n += entry.delayed ? 1 : 0;
        }
        return n;
    };
    ASSERT_EQ(delayedCount(), 1) << "registered";
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_EQ(delayedCount(), 1) << "after the first turn change";
    game->setActivePlayer(players[0]->getPlayerId());
    EXPECT_EQ(delayedCount(), 1) << "after the second turn change";
    game->setActivePhase(kBeginCombat);
    // Static$ True: the delayed trigger runs itself as the phase begins, with no offer to resolve.
    bool cantAttack = false;
    bool remembers = false;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.delayed) {
            continue;
        }
        for (const RememberedObject &object : entry.remembered) {
            remembers = remembers || object.card == bear;
        }
        cantAttack = cantAttack || entry.statics.contains(QStringLiteral("STCantAttack"));
    }
    EXPECT_TRUE(remembers) << "the Effect remembers the creature the delayed trigger carried";
    EXPECT_TRUE(cantAttack);
    CombatAttack probe;
    probe.attackerPlayerId = players[0]->getPlayerId();
    probe.attackerCardId = bear->getId();
    probe.defenderPlayerId = players[1]->getPlayerId();
    EXPECT_FALSE(combatRestrictionIssues(game, server.library, {probe}, false).isEmpty());
}

TEST_F(FourCombatAdditionsTest, CombatDamageSinceLastTurnGatesTheUpkeepTrigger)
{
    startGame();
    Server_Card *monarch = put(players[0], "Test Monarch");
    ASSERT_NE(monarch, nullptr);
    game->setActivePhase(kUpkeep);
    ASSERT_EQ(offersOn(players[0]), 1) << "no combat damage yet";
    // Clear the offer by resolving it, then take combat damage: the gate fails.
    Server_Card *first = firstOffer(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], first, ges), Response::RespOk);
    game->notePlayerDamage(players[0]->getPlayerId(), 3, true);
    game->setActivePhase(kUpkeep + 1);
    game->setActivePhase(kUpkeep);
    EXPECT_EQ(offersOn(players[0]), 0) << "combat damage since the last turn blocks the trigger";
    // Their own turn ends: the mark is cleared and the trigger is offered again.
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(kUpkeep);
    EXPECT_EQ(offersOn(players[0]), 1);
}
