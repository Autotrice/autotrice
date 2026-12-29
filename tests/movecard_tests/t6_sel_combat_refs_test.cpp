/** @file t6_sel_combat_refs_test.cpp
 *  @brief t6-sel-combat-refs: the remaining combat references. The forms still missing after the
 *         first pass (`blockingSelf`, `blockingCreatureYouCtrl`, `blockingEnchanted`,
 *         `blockingEquipped`, `isBlockedByRemembered`, `blockedValidThisTurn <sel>`) are named,
 *         accepted only where the call site sets allowCombatRefs, and matched from the facts the
 *         server fills; the shared `ValidTgts$` seam now opts in for every targeting API.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"goblin", "Name:Test Goblin\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Goblin", "main");
    return deck.writeToString_Native().toStdString();
}

CardFacts creatureFacts()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    return f;
}

/// A selector as a call site that reads combat parses it.
ValidSelector combatSelector(const char *text)
{
    return ValidSelector::parse(QString::fromLatin1(text), false, false, true);
}

Match test(const char *selector, const CardFacts &facts)
{
    return combatSelector(selector).matches(facts);
}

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
    CardScriptLibrary library;
    const CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

class T6SelCombatRefsTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts @p card into the combat as an attacker of @p defender; @p blockers are declared for it when settled.
    void attack(Server_Card *card, int defender, const QList<Server_Card *> &blockers = {})
    {
        card->setAttacking(true);
        CombatAttack a;
        a.attackerPlayerId = card->getZone()->getPlayer()->getPlayerId();
        a.attackerCardId = card->getId();
        a.defenderPlayerId = defender;
        for (Server_Card *b : blockers) {
            a.blockers.append({b->getZone()->getPlayer()->getPlayerId(), b->getId()});
        }
        a.blocked = !blockers.isEmpty();
        game->getCombat().setAttack(a);
        game->getCombat().setBlockersConfirmed(true);
    }

    /// The facts of @p card as a resolve with @p source and @p you reads them.
    CardFacts facts(Server_Card *card, Server_Card *source, Server_Player *you)
    {
        CardFacts out = serverrules::factsOf(server.library, card, you && card->getZone()->getPlayer() == you);
        serverrules::fillCombatRelations(out, card, source, nullptr, game->getCombat(), you);
        return out;
    }
};

} // namespace

// T6-SEL-COMBAT-REFS: each remaining form is refused by default and accepted where the call site opts in.
TEST(CombatRefsParse, RemainingFormsNeedTheCallSite)
{
    const char *gated[] = {"Creature.isBlockedByRemembered",   "Creature.blockingSelf",
                           "Creature.blockingCreatureYouCtrl", "Creature.blockingEnchanted",
                           "Creature.blockingEquipped",        "Creature.blockedValidThisTurn Goblin"};
    for (const char *form : gated) {
        EXPECT_FALSE(ValidSelector::parse(form).isSupported()) << form;
        EXPECT_TRUE(combatSelector(form).isSupported()) << form;
    }
}

// T6-SEL-COMBAT-REFS: the aliases read the facts their source-relative form reads, and the new block facts stay
// Unknown until a caller reads the combat.
TEST(CombatRefsMatch, RemainingFormsReadTheirFacts)
{
    CardFacts f = creatureFacts();
    f.blockedByRememberedKnown = true;
    f.blockedByRemembered = true;
    EXPECT_EQ(test("Creature.isBlockedByRemembered", f), Match::Yes);
    f.blockingSourceKnown = true;
    f.blockingSource = true;
    EXPECT_EQ(test("Creature.blockingSelf", f), Match::Yes);
    f.combat.blockingYouCtrlKnown = true;
    f.combat.blockingYouCtrl = true;
    EXPECT_EQ(test("Creature.blockingCreatureYouCtrl", f), Match::Yes);
    f.combat.blockingAttachedSourceKnown = true;
    f.combat.blockingAttachedSource = true;
    EXPECT_EQ(test("Creature.blockingEnchanted", f), Match::Yes);
    EXPECT_EQ(test("Creature.blockingEquipped", f), Match::Yes);

    const CardFacts unread = creatureFacts();
    EXPECT_EQ(test("Creature.isBlockedByRemembered", unread), Match::Unknown);
    EXPECT_EQ(test("Creature.blockingSelf", unread), Match::Unknown);
    EXPECT_EQ(test("Creature.blockingCreatureYouCtrl", unread), Match::Unknown);
    EXPECT_EQ(test("Creature.blockingEnchanted", unread), Match::Unknown);

    // blockedValidThisTurn reads the blocking role: a card that is not blocking is a firm no.
    CardFacts notBlocking = creatureFacts();
    notBlocking.blockingKnown = true;
    EXPECT_EQ(test("Creature.blockedValidThisTurn Goblin", notBlocking), Match::No);
}

// `attacking <player spec>` answers the players the facts name, EnchantedPlayer included.
TEST(CombatRefsMatch, AttackingEnchantedPlayer)
{
    CardFacts f = creatureFacts();
    f.attacking = true;
    f.sourceKnown = true;
    f.sourceEnchantedPlayerId = 7;
    f.combat.attackingDefenderKnown = true;
    f.combat.attackingDefenderId = 7;
    EXPECT_EQ(test("Creature.attacking EnchantedPlayer", f), Match::Yes);
    f.combat.attackingDefenderId = 9;
    EXPECT_EQ(test("Creature.attacking EnchantedPlayer", f), Match::No);
}

// The shared `ValidTgts$` seam: every API that targets a card reads the combat relations, since target
// legality fills them; only a cost that sacrifices the source loses the entry they read.
TEST(CombatRefsScriptSupport, ValidTgtsReadsCombatForEveryTargetingApi)
{
    auto reasons = [](const char *text) { return checkAbilityLink(ScriptAbility::parse(text), false); };
    EXPECT_TRUE(reasons("SP$ TargetOnly | ValidTgts$ Creature.blockedThisTurn").isEmpty());
    // A ChangeZone needs its zones to be readable at all; the combat form is what this checks.
    EXPECT_TRUE(
        reasons("SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature.blockedBySource")
            .isEmpty());
    EXPECT_TRUE(reasons("SP$ GainControl | ValidTgts$ Creature.attackedYouThisTurn").isEmpty());
    EXPECT_TRUE(reasons("SP$ DealDamage | Cost$ Sac<1/CARDNAME> | ValidTgts$ Creature.blockingSource")
                    .contains("valid:ValidTgts.blockingSource")); // #2170 names the target parameter
}

// The server fills the block facts the new forms read from the combat state and the source's attachment.
TEST_F(T6SelCombatRefsTest, BlockingRelationsReadTheCombat)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    ASSERT_TRUE(attacker && blocker && source && other);
    attack(attacker, players[1]->getPlayerId(), {blocker});

    // blockingCreatureYouCtrl: the blocked attacker is controlled by the resolving player.
    EXPECT_EQ(test("Creature.blockingCreatureYouCtrl", facts(blocker, nullptr, players[0])), Match::Yes);
    EXPECT_EQ(test("Creature.blockingCreatureYouCtrl", facts(blocker, nullptr, players[2])), Match::No);
    // blockingSelf: the blocked attacker is the source itself.
    EXPECT_EQ(test("Creature.blockingSelf", facts(blocker, attacker, players[1])), Match::Yes);
    EXPECT_EQ(test("Creature.blockingSelf", facts(blocker, other, players[1])), Match::No);
    // blockingEnchanted / blockingEquipped: the source is attached to the blocked attacker.
    source->setParentCard(attacker);
    EXPECT_EQ(test("Creature.blockingEnchanted", facts(blocker, source, players[1])), Match::Yes);
    EXPECT_EQ(test("Creature.blockingEquipped", facts(blocker, source, players[1])), Match::Yes);
    // A source attached elsewhere is a firm no.
    Server_Card *bystander = put(players[2], "Test Bear");
    ASSERT_TRUE(bystander);
    other->setParentCard(bystander);
    EXPECT_EQ(test("Creature.blockingEnchanted", facts(blocker, other, players[1])), Match::No);
}
