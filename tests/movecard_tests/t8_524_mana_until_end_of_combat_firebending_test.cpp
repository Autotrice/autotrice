/** @file t8_524_mana_until_end_of_combat_firebending_test.cpp
 *  @brief Mana until end of combat (`CombatMana$ True`) and the Firebending keyword: the mana a `DB$ Mana` makes
 *         survives the combat steps and empties as combat ends, and `K:Firebending:<N>` is the Attacks trigger that
 *         makes it. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code's RNG entry point (a standard test builds standalone).
RNG_Abstract *rng = nullptr;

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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

// Made-up cards: the mechanics come from the `K:` line and the SVar only.
const char *kFirebender = "Name:Test Firebender\nManaCost:1 R\nTypes:Creature Human Soldier\nPT:2/2\nK:Firebending:1\n";
const char *kFireSage =
    "Name:Test Fire Sage\nManaCost:1 R\nTypes:Creature Human Wizard\nPT:2/2\nK:Firebending:X\nSVar:X:Number$2\n";
const char *kFireNoX = "Name:Test Fire Novice\nManaCost:R\nTypes:Creature Human Wizard\nPT:1/1\nK:Firebending:X\n";
// The X form as the real scripts write it: a third field with the reader's text.
const char *kFirePower = "Name:Test Fire Captain\nManaCost:1 R\nTypes:Creature Human Soldier\nPT:3/3\n"
                         "K:Firebending:X:, where X is CARDNAME's power.\nSVar:X:Count$CardPower\n";
const char *kFireZero = "Name:Test Fire Pacifist\nManaCost:1 R\nTypes:Creature Human Monk\nPT:0/4\n"
                        "K:Firebending:X:, where X is this creature's power.\nSVar:X:Count$CardPower\n";
const char *kFireCrowd = "Name:Test Fire Marshal\nManaCost:2 R\nTypes:Creature Human Soldier\nPT:3/5\n"
                         "K:Firebending:X:, where X is the number of creatures you control.\n"
                         "SVar:X:Count$Valid Creature.YouCtrl\n";
const char *kFireVeteran = "Name:Test Fire Veteran\nManaCost:1 R\nTypes:Creature Human Soldier\nPT:2/2\n"
                           "K:Firebending:X:, where X is the number of experience counters you have.\n"
                           "SVar:X:Count$YourCountersExperience\n";
const char *kFireUnread = "Name:Test Fire Mystic\nManaCost:1 R\nTypes:Creature Human Monk\nPT:2/2\n"
                          "K:Firebending:X:, where X is a riddle.\nSVar:X:Count$NoSuchCountAnywhere\n";
const char *kRoku = "Name:Test Roku\nManaCost:3 R\nTypes:Creature Human Avatar\nPT:3/3\n"
                    "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigMana\n"
                    "SVar:TrigMana:DB$ Mana | Produced$ R | Amount$ 2 | CombatMana$ True\n";
const char *kLasting = "Name:Test Lasting\nManaCost:R\nTypes:Instant\n"
                       "A:SP$ Mana | Produced$ R | Amount$ 1 | PersistentMana$ True\n";
const char *kCombatSurge = "Name:Test Combat Surge\nManaCost:R\nTypes:Instant\n"
                           "A:SP$ Mana | Produced$ R | Amount$ 1 | CombatMana$ True\n";
const char *kEmber = "Name:Test Ember\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Firebender",   "Test Firebender",    "Test Fire Sage",    "Test Fire Sage",    "Test Fire Novice",
          "Test Fire Novice",  "Test Roku",          "Test Roku",         "Test Lasting",      "Test Lasting",
          "Test Combat Surge", "Test Combat Surge",  "Test Ember",        "Test Ember",        "Test Bear",
          "Test Fire Captain", "Test Fire Pacifist", "Test Fire Marshal", "Test Fire Veteran", "Test Fire Mystic"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CombatManaFirebendingTest : public ::testing::Test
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
        server.library.addScript("firebender", kFirebender);
        server.library.addScript("firesage", kFireSage);
        server.library.addScript("firenox", kFireNoX);
        server.library.addScript("firepower", kFirePower);
        server.library.addScript("firezero", kFireZero);
        server.library.addScript("firecrowd", kFireCrowd);
        server.library.addScript("fireveteran", kFireVeteran);
        server.library.addScript("fireunread", kFireUnread);
        server.library.addScript("roku", kRoku);
        server.library.addScript("lasting", kLasting);
        server.library.addScript("combatsurge", kCombatSurge);
        server.library.addScript("ember", kEmber);
        server.library.addScript("bear", kBear);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *source = zone(player, from);
            Server_CardZone *dest = zone(player, to);
            const QList<Server_Card *> cards = source->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                // A hidden zone addresses its cards by position, the hand by id.
                move.set_card_id(from == ZoneNames::DECK ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, source, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode code = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode payCost(Server_Card *spell)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        GameEventStorage ges;
        return players[0]->cmdPayCost(cmd, rc, ges);
    }

    Response::ResponseCode undoMana()
    {
        Command_UndoMana cmd;
        GameEventStorage ges;
        return players[0]->cmdUndoMana(cmd, rc, ges);
    }

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm()
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static int pool(Server_Player *player, QChar letter)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        const Server_Counter *counter = player->getCounters().value(id, nullptr);
        return counter ? counter->getCount() : 0;
    }

    void floatMana(QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(players[0], letter);
        ASSERT_GE(id, 0);
        ASSERT_TRUE(players[0]->getCounters().value(id)->setCount(amount));
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;
    static constexpr int kCombatDamage = 7;
    static constexpr int kEndOfCombat = 8;
    static constexpr int kMainTwo = 9;

    /// The Firebending line of @p face is not read: the keyword and the trigger it stands for both say so.
    static void expectManual(const rules::CardFace &face)
    {
        const rules::FaceSupport support = rules::checkSupport(face);
        ASSERT_EQ(support.abilities.size(), 1);
        EXPECT_FALSE(support.abilities[0].supported);
        EXPECT_TRUE(support.abilities[0].reasons.contains(QStringLiteral("expr:Mana.Amount")))
            << support.abilities[0].reasons.join(QStringLiteral(", ")).toStdString();
        ASSERT_EQ(support.keywordLines.size(), 1);
        EXPECT_FALSE(support.keywordLines[0].parsed);
        EXPECT_EQ(support.keywordLines[0].reasons, QStringList{QStringLiteral("keyword:Firebending.amount")});
    }

    void addPlusCounters(Server_Card *card, int count)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type("P1P1");
        cmd.set_counter_value(count);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
        game->recomputeStatics(ges); // as processGameCommand does after every command
    }

    /// Puts @p name on player 0's battlefield, declares it against player 1 and confirms, returning it.
    Server_Card *attackWith(const QString &name)
    {
        Server_Card *card = put(players[0], name, ZoneNames::TABLE);
        EXPECT_EQ(declare(players[0], card, players[1]->getPlayerId()), Response::RespOk);
        EXPECT_EQ(confirm(), Response::RespOk);
        return card;
    }

    ResponseContainer rc{0};
};

TEST_F(CombatManaFirebendingTest, CombatManaParamIsSupported)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Mana | Produced$ R | Amount$ 2 | CombatMana$ True")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Mana | Produced$ R | CombatMana$ Maybe")).isEmpty());
}

TEST_F(CombatManaFirebendingTest, FirebendingExpandsToTheAttacksTriggerThatMakesCombatMana)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kFirebender));
    ASSERT_EQ(script.faces.size(), 1);
    bool found = false;
    for (const rules::ScriptAbility &trigger : script.faces[0].triggers) {
        if (trigger.kind == QLatin1String("Mode") && trigger.api == QLatin1String("Attacks") &&
            trigger.param(QStringLiteral("Execute")) == QLatin1String("FirebendTrig")) {
            found = true;
            EXPECT_EQ(trigger.param(QStringLiteral("ValidCard")), QLatin1String("Card.Self"));
        }
    }
    EXPECT_TRUE(found) << "Firebending:1 must expand to an Attacks trigger";
    EXPECT_EQ(script.faces[0].svars.value(QStringLiteral("FirebendTrig")),
              QLatin1String("DB$ Mana | Produced$ R | Amount$ 1 | CombatMana$ True"));

    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    EXPECT_FALSE(support.abilities.isEmpty());
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString() << ' '
                                       << ability.reasons.join(QStringLiteral(", ")).toStdString();
    }
    bool keywordSeen = false;
    for (const rules::KeywordSupport &keyword : support.keywordLines) {
        if (keyword.family == QLatin1String("Firebending")) {
            keywordSeen = true;
            EXPECT_TRUE(keyword.parsed) << keyword.reasons.join(QStringLiteral(", ")).toStdString();
        }
    }
    EXPECT_TRUE(keywordSeen);
}

TEST_F(CombatManaFirebendingTest, FirebendingXReadsTheFacesXSvarAndStaysManualWithoutOne)
{
    const rules::CardScript sage = rules::CardScript::parse(QString::fromLatin1(kFireSage));
    ASSERT_EQ(sage.faces.size(), 1);
    EXPECT_EQ(sage.faces[0].svars.value(QStringLiteral("FirebendTrig")),
              QLatin1String("DB$ Mana | Produced$ R | Amount$ X | CombatMana$ True"));
    const rules::FaceSupport sageSupport = rules::checkSupport(sage.faces[0]);
    for (const rules::AbilitySupport &ability : sageSupport.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString() << ' '
                                       << ability.reasons.join(QStringLiteral(", ")).toStdString();
    }

    // No SVar X: the amount can't be read, so the keyword and its trigger stay manual.
    const rules::CardScript novice = rules::CardScript::parse(QString::fromLatin1(kFireNoX));
    ASSERT_EQ(novice.faces.size(), 1);
    expectManual(novice.faces[0]);
}

TEST_F(CombatManaFirebendingTest, FirebendingXWithItsTextIsReadLikeTheBareForm)
{
    for (const char *text : {kFirePower, kFireZero, kFireCrowd, kFireVeteran}) {
        const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
        ASSERT_EQ(script.faces.size(), 1);
        // The creature's own power is read from the attacker, so it is unknown once the creature has left.
        const bool power =
            script.faces[0].svars.value(QStringLiteral("X")).trimmed() == QLatin1String("Count$CardPower");
        EXPECT_EQ(script.faces[0].svars.value(QStringLiteral("FirebendTrig")),
                  QStringLiteral("DB$ Mana | Produced$ R | Amount$ %1 | CombatMana$ True")
                      .arg(power ? QStringLiteral("TriggeredAttacker$CardPower") : QStringLiteral("X")))
            << text;
        const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
        ASSERT_EQ(support.abilities.size(), 1) << text;
        EXPECT_TRUE(support.abilities[0].supported)
            << text << support.abilities[0].reasons.join(QStringLiteral(", ")).toStdString();
        ASSERT_EQ(support.keywordLines.size(), 1) << text;
        EXPECT_TRUE(support.keywordLines[0].parsed) << text;
    }
}

TEST_F(CombatManaFirebendingTest, AnUnreadableFirebendingAmountIsManualNotSilent)
{
    for (const char *line : {"K:Firebending", "K:Firebending:", "K:Firebending:0", "K:Firebending:Y",
                             "K:Firebending:2:, where X is odd.", "K:Firebending:X:Creature.YouCtrl"}) {
        const rules::CardScript script = rules::CardScript::parse(
            QStringLiteral("Name:Test Fire Oddity\nManaCost:R\nTypes:Creature Human\nPT:1/1\n%1\n"
                           "SVar:X:Count$CardPower\n")
                .arg(QString::fromLatin1(line)));
        ASSERT_EQ(script.faces.size(), 1);
        SCOPED_TRACE(line);
        expectManual(script.faces[0]);
    }
    for (const char *name : {"Test Fire Novice", "Test Fire Mystic"}) {
        Response_CardSupport info;
        ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QString::fromLatin1(name), QString(), info));
        EXPECT_EQ(info.status(), Response_CardSupport::MANUAL) << name;
        EXPECT_GT(info.reasons_size(), 0) << name;
    }
    Response_CardSupport info;
    ASSERT_TRUE(
        serverrules::describeCardSupport(&server.library, QStringLiteral("Test Fire Captain"), QString(), info));
    EXPECT_EQ(info.status(), Response_CardSupport::AUTOMATED);
}

TEST_F(CombatManaFirebendingTest, FirebendingXAddsThePowerAsTheTriggerResolves)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *captain = attackWith("Test Fire Captain");
    ASSERT_NE(captain, nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1);
    addPlusCounters(captain, 2); // a printed 3/3, now 5/5: the power counts as the trigger resolves
    ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 5);
    game->setActivePhase(kCombatDamage);
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 5);
    game->setActivePhase(kMainTwo);
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 0);
}

// CR 608.2h: a trigger whose attacker has left the battlefield still reads its last known power (counters included).
TEST_F(CombatManaFirebendingTest, FirebendingXOfAPowerUsesTheLastKnownPowerOnceTheAttackerIsGone)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *captain = attackWith("Test Fire Captain");
    ASSERT_NE(captain, nullptr);
    addPlusCounters(captain, 2);
    CardToMove move;
    move.set_card_id(captain->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 5) << "the power it last had on the battlefield";
}

TEST_F(CombatManaFirebendingTest, FirebendingXCountsTheCreaturesYouControl)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_NE(attackWith("Test Fire Marshal"), nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 2);
}

TEST_F(CombatManaFirebendingTest, FirebendingXOfZeroResolvesAndAddsNothing)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    for (const char *name : {"Test Fire Pacifist", "Test Fire Veteran"}) {
        Server_Card *card = put(players[0], name, ZoneNames::TABLE);
        ASSERT_EQ(declare(players[0], card, players[1]->getPlayerId()), Response::RespOk) << name;
    }
    ASSERT_EQ(confirm(), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 2) << "X = 0 is still a trigger";
    while (!offers(players[0]).isEmpty()) {
        const auto before = offers(players[0]).size();
        ASSERT_EQ(resolve(players[0], offers(players[0]).last()), Response::RespOk);
        ASSERT_LT(offers(players[0]).size(), before);
    }
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 0);
}

TEST_F(CombatManaFirebendingTest, FirebendingManaSurvivesTheCombatStepsAndEmptiesInMainTwo)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    ASSERT_NE(attackWith("Test Firebender"), nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the Firebending trigger is offered on attack";
    ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
    ASSERT_EQ(pool(players[0], QLatin1Char('R')), 1);

    for (int phase : {kDeclareBlockers, kCombatDamage, kEndOfCombat}) {
        game->setActivePhase(phase);
        EXPECT_EQ(pool(players[0], QLatin1Char('R')), 1) << "phase " << phase;
    }
    game->setActivePhase(kMainTwo);
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 0) << "until end of combat, not until end of turn";
}

TEST_F(CombatManaFirebendingTest, CombatManaUndoesWithTheTrigger)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    ASSERT_NE(attackWith("Test Firebender"), nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
    ASSERT_EQ(pool(players[0], QLatin1Char('R')), 1);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 0);
    game->setActivePhase(kDeclareBlockers);
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 0) << "undone combat mana does not linger";
}

TEST_F(CombatManaFirebendingTest, PersistentManaOutlivesCombatMana)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    ASSERT_NE(attackWith("Test Firebender"), nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
    Server_Card *lasting = put(players[0], "Test Lasting", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], lasting), Response::RespOk);
    ASSERT_EQ(pool(players[0], QLatin1Char('R')), 2);

    game->setActivePhase(kDeclareBlockers);
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 2);
    game->setActivePhase(kMainTwo);
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 1) << "only the PersistentMana$ True mana is left";
}

TEST_F(CombatManaFirebendingTest, UndoingAPaymentRestoresTheCombatBound)
{
    // The payment spent combat-bound mana; undoing it must give back combat-bound mana, not ordinary
    // PersistentMana, or it would survive the end of combat.
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *surge = put(players[0], "Test Combat Surge", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], surge), Response::RespOk);
    ASSERT_EQ(pool(players[0], QLatin1Char('R')), 1);
    Server_Card *ember = put(players[0], "Test Ember", ZoneNames::STACK);
    ASSERT_EQ(payCost(ember), Response::RespOk);
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 0);

    ASSERT_EQ(undoMana(), Response::RespOk);
    ASSERT_EQ(pool(players[0], QLatin1Char('R')), 1);
    game->setActivePhase(kMainTwo);
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 0) << "the restored mana is still CombatMana";
}

TEST_F(CombatManaFirebendingTest, OrdinaryFloatingManaStillEmptiesAtTheStepEnd)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    floatMana(QLatin1Char('R'), 1);
    ASSERT_EQ(pool(players[0], QLatin1Char('R')), 1);
    game->setActivePhase(kDeclareBlockers);
    EXPECT_EQ(pool(players[0], QLatin1Char('R')), 0);
}

} // namespace
