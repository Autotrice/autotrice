/** @file overload_test.cpp
 *  @brief Tests for KW-OVERLOAD (CR 702.96): `K:Overload:<cost>` is an alternative cost the payer picks with alt_cost;
 *         the spell remembers it was overloaded and resolves its "each" text with no targets. Real Forge scripts are
 *         read from FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"rift", "Name:Test Rift\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ ChangeZone | ValidTgts$ Permanent.nonLand+YouDontCtrl | TgtPrompt$ Select target | "
             "Origin$ Battlefield | Destination$ Hand | SpellDescription$ Return target.\nK:Overload:6 U\n"},
    {"blast", "Name:Test Blast\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ Destroy | ValidTgts$ Artifact.YouDontCtrl | SpellDescription$ Destroy target artifact.\n"
              "K:Overload:4 R\n"},
};

/// The real script of @p file ("f/fierce_guardianship.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"c/cyclonic_rift.txt", "cyclonic rift"},
    {"m/mind_rake.txt", "mind rake"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Relic", "Test Rift", "Test Blast"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Island", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

struct Pay
{
    bool preview = false;
    int kicks = -1; ///< times kicked; negative sends none
    bool alt = false;
    bool buyback = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class OverloadTest : public ::testing::Test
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
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.kicks >= 0) {
            cmd.set_kicks(p.kicks);
        }
        if (p.buyback) {
            cmd.set_buyback(true);
        }
        if (p.alt) {
            cmd.set_alt_cost(true);
        }
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        for (int i = 0; i < p.sources.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.sources[i]);
            if (!p.sourceChoice.value(i).isEmpty()) {
                source->add_choice(p.sourceChoice[i].toStdString());
            }
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Moves every card called @p name out of the hand of @p player into the library.
    static void emptyHandOf(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                move(player, card, ZoneNames::HAND, ZoneNames::DECK);
            }
        }
    }

    /// Answers the open prompt with option @p index, or cancels it when negative.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        if (index < 0) {
            cmd.set_cancel(true);
        } else {
            cmd.add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};


/// Casts @p name onto the stack and returns the spell.
#define CAST(spell, name, p) Server_Card *spell = put(p, name, ZoneNames::STACK); ASSERT_NE(spell, nullptr)

/// Every reason @p support gives, empty when the whole face is automated.
QStringList gaps(const rules::FaceSupport &support)
{
    QStringList out = support.vetoReasons;
    for (const rules::KeywordSupport &k : support.keywordLines) {
        out << k.reasons;
    }
    for (const rules::AbilitySupport &a : support.abilities) {
        out << a.reasons;
    }
    return out;
}

TEST(OverloadScriptTest, OverloadKeywordBecomesAnAltCostAndAnEachSpell)
{
    const rules::CardScript script = rules::CardScript::parse(
        "Name:Test Rift\nManaCost:1 U\nTypes:Instant\n"
        "A:SP$ ChangeZone | ValidTgts$ Permanent.nonLand+YouDontCtrl | TgtPrompt$ Select target | Origin$ Battlefield | "
        "Destination$ Hand\nK:Overload:6 U\n");
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces[0];
    const rules::ScriptAbility each = rules::ScriptAbility::parse(face.svars.value(rules::kOverloadSpellSVar));
    EXPECT_EQ(each.api, "ChangeZoneAll");
    EXPECT_EQ(each.param("ChangeType"), "Permanent.nonLand+YouDontCtrl");
    EXPECT_EQ(each.param("Destination"), "Hand");
    EXPECT_FALSE(each.has("ValidTgts"));
    EXPECT_FALSE(each.has("TgtPrompt"));
    bool altCost = false;
    for (const rules::ScriptAbility &s : face.statics) {
        altCost = altCost || (s.api == "AlternativeCost" && s.param("Overload") == "True" && s.param("Cost") == "6 U");
    }
    EXPECT_TRUE(altCost);
    EXPECT_TRUE(gaps(rules::checkSupport(face)).isEmpty()) << gaps(rules::checkSupport(face)).join(", ").toStdString();
}

TEST(OverloadScriptTest, AnEachFormTheServerDoesNotKnowLeavesOverloadManual)
{
    // Mind Rake: "target player discards" has no "each" card form here; the keyword names why and no alt cost is made.
    const rules::CardScript script = rules::CardScript::parse(
        "Name:Test Rake\nManaCost:2 B\nTypes:Sorcery\nA:SP$ Discard | ValidTgts$ Player | NumCards$ 2 | Mode$ TgtChoose\n"
        "K:Overload:1 B B\n");
    const rules::CardFace &face = script.faces[0];
    EXPECT_FALSE(face.svars.contains(rules::kOverloadSpellSVar));
    for (const rules::ScriptAbility &s : face.statics) {
        EXPECT_NE(s.api, "AlternativeCost");
    }
    bool named = false;
    for (const rules::KeywordSupport &k : rules::checkSupport(face).keywordLines) {
        for (const QString &r : k.reasons) {
            named = named || r.startsWith("keyword:Overload.");
        }
    }
    EXPECT_TRUE(named);
}

TEST_F(OverloadTest, OverloadedRiftReturnsEveryNonlandPermanentTheOpponentsControl)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *them = players[1];
    Server_Card *mine = put(me, "Test Bear");
    Server_Card *theirBear = put(them, "Test Bear");
    Server_Card *theirSecond = put(them, "Test Bear");
    Server_Card *theirRelic = put(them, "Test Relic");
    put(them, "Forest");
    ASSERT_TRUE(mine && theirBear && theirSecond && theirRelic);
    CAST(spell, "Test Rift", me);
    setPool(me, "u", 1);
    setPool(me, "g", 6);
    GameEventStorage ges;
    const Paid paid = pay(me, spell, ges, Pay{.alt = true});
    ASSERT_TRUE(paid.response.paid());
    EXPECT_TRUE(paid.response.alt_cost_paid());
    EXPECT_TRUE(spell->isOverloaded());
    EXPECT_EQ(pool(me, "u"), 0);
    EXPECT_EQ(pool(me, "g"), 0);

    ASSERT_EQ(resolve(me, spell, ges), Response::RespOk);
    const QList<Server_Card *> table = zone(them, ZoneNames::TABLE)->getCards();
    EXPECT_EQ(table.size(), 1) << "only their land stays";
    EXPECT_EQ(zone(me, ZoneNames::TABLE)->getCards().size(), 1) << "my own creature stays";
    int returned = 0;
    for (Server_Card *c : zone(them, ZoneNames::HAND)->getCards()) {
        returned += c->getName() == "Test Bear" || c->getName() == "Test Relic" ? 1 : 0;
    }
    EXPECT_EQ(returned, 3);
}

TEST_F(OverloadTest, UndoingTheOverloadPaymentClearsTheMark)
{
    startGame();
    Server_Player *me = players[0];
    CAST(spell, "Test Blast", me);
    setPool(me, "r", 1);
    setPool(me, "g", 4);
    GameEventStorage ges;
    ASSERT_TRUE(pay(me, spell, ges, Pay{.alt = true}).response.paid());
    ASSERT_TRUE(spell->isOverloaded());
    ASSERT_EQ(undoMana(me, ges), Response::RespOk);
    EXPECT_FALSE(spell->isOverloaded());
    EXPECT_EQ(pool(me, "r"), 1);
    EXPECT_EQ(pool(me, "g"), 4);
}

TEST_F(OverloadTest, OverloadedBlastDestroysEachArtifactTheOpponentsControl)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *them = players[1];
    put(me, "Test Relic");
    put(them, "Test Relic");
    CAST(spell, "Test Blast", me);
    setPool(me, "r", 1);
    setPool(me, "g", 4);
    GameEventStorage ges;
    ASSERT_TRUE(pay(me, spell, ges, Pay{.alt = true}).response.paid());
    ASSERT_EQ(resolve(me, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(them, ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(them, ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(me, ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(OverloadTest, RealCyclonicRiftIsFullyAutomatedWithItsOverload)
{
    if (realScript("c/cyclonic_rift.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const rules::CardScript script = rules::CardScript::parse(realScript("c/cyclonic_rift.txt"));
    const QStringList why = gaps(rules::checkSupport(script.faces[0]));
    EXPECT_TRUE(why.isEmpty()) << why.join(", ").toStdString();
    EXPECT_TRUE(script.faces[0].svars.contains(rules::kOverloadSpellSVar));
}

} // namespace
