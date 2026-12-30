/** @file t8_673_announced_choices_on_cast_test.cpp
 *  @brief ANNOUNCED-NUMBER / ANNOUNCED-COST: the caster announces a number, or how often each additional cost is paid,
 *         while casting (CR 601.2b); payment charges it and the effect reads it.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cast_number.h>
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

// Made-up cards with the shapes of Primitive Justice (two counts announced, each a repeated additional cost) and
// Liquid Fire (a number from a range announced while casting).
const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"justice",
     "Name:Test Justice\nManaCost:1 R\nTypes:Sorcery\n"
     "S:Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Cost$ 1 R | Amount$ TimesR | EffectZone$ All\n"
     "S:Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Cost$ 1 G | Amount$ TimesG | EffectZone$ All\n"
     "A:SP$ Destroy | Announce$ TimesR,TimesG | ValidTgts$ Artifact | SubAbility$ DBDestroy2\n"
     "SVar:DBDestroy2:DB$ Destroy | ValidTgts$ Artifact | TargetUnique$ True | TargetMin$ TimesR | TargetMax$ TimesR | "
     "SubAbility$ DBDestroy3\n"
     "SVar:DBDestroy3:DB$ Destroy | ValidTgts$ Artifact | TargetUnique$ True | TargetMin$ TimesG | TargetMax$ TimesG | "
     "SubAbility$ DBGainLife\n"
     "SVar:DBGainLife:DB$ GainLife | LifeAmount$ TimesG\n"
     "SVar:TimesR:Number$0\nSVar:TimesG:Number$0\n"},
    {"fire", "Name:Test Fire\nManaCost:4 R R\nTypes:Sorcery\n"
             "A:SP$ DealDamage | AnnounceType$ ChooseNumber | Min$ 0 | Max$ 5 | ValidTgts$ Creature | NumDmg$ X | "
             "SubAbility$ DBDmg\n"
             "SVar:DBDmg:DB$ DealDamage | Defined$ TargetedController | NumDmg$ Y\n"
             "SVar:X:Count$ChosenNumber\nSVar:Y:SVar$X/NMinus.5\n"},
    {"echo", "Name:Test Echo\nManaCost:U\nTypes:Instant\n"
             "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell\n"},
    {"idol", "Name:Test Idol\nManaCost:2\nTypes:Artifact\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:6/6\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Justice", "Test Fire", "Test Echo", "Test Idol", "Test Idol", "Test Idol", "Test Ogre", "Test Bear"}) {
        deck.addCard(name, "main");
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
    bool buyback = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class T8673AnnouncedChoicesTest : public ::testing::Test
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

    static bool hasOfferedTrigger(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return true;
            }
        }
        return false;
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    /// Casts @p name (hand to stack) and runs the cast-time questions, as the command processor does after a move.
    Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_Card *held = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                held = card;
            }
        }
        if (!held) {
            held = put(player, name, ZoneNames::HAND);
        }
        if (!held) {
            return nullptr;
        }
        CardToMove toStack;
        toStack.set_card_id(held->getId());
        GameEventStorage ges;
        EXPECT_EQ(
            player->moveCard(ges, zone(player, ZoneNames::HAND), {&toStack}, zone(player, ZoneNames::STACK), 0, 0),
            Response::RespOk);
        game->openCastChoices(ges);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    /// Answers a pick-one question with option @p index.
    Response::ResponseCode pick(Server_Player *player, int index)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(game->getPendingResolve() ? game->getPendingResolve()->promptId : 0);
        cmd.add_option(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Answers a "how many" question with @p amount.
    Response::ResponseCode amount(Server_Player *player, int amount)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(game->getPendingResolve() ? game->getPendingResolve()->promptId : 0);
        cmd.add_amount(amount);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// The card called @p name on the stack other than @p except, or nullptr.
    static Server_Card *onStack(Server_Player *player, const QString &name, const Server_Card *except = nullptr)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card != except && card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static int countOf(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }
};

TEST_F(T8673AnnouncedChoicesTest, TwoCountsAreAskedShownChargedAndReadByTheEffect)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *foe = players[1];
    QList<Server_Card *> idols;
    for (int i = 0; i < 3; ++i) {
        idols << put(foe, "Test Idol");
    }
    Server_Card *spell = cast(p, "Test Justice");
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts);
    EXPECT_EQ(amount(p, -1), Response::RespContextError);
    ASSERT_EQ(amount(p, 1), Response::RespOk); // {1}{R} once
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the second count";
    ASSERT_EQ(amount(p, 1), Response::RespOk); // {1}{G} once
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(spell->getAnnouncedCounts(), (QList<int>{1, 1}));
    EXPECT_TRUE(spell->getAnnotation().contains("Announced (1 R): 1"));

    setPool(p, "r", 3);
    setPool(p, "g", 3);
    GameEventStorage paying;
    const Paid paid = pay(p, spell, paying);
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(pool(p, "r") + pool(p, "g"), 0) << "{1}{R} plus {1}{R} plus {1}{G}";

    GameEventStorage undoPay;
    ASSERT_EQ(undoMana(p, undoPay), Response::RespOk);
    EXPECT_EQ(pool(p, "r"), 3);
    EXPECT_EQ(pool(p, "g"), 3);
    EXPECT_EQ(spell->getAnnouncedCounts(), (QList<int>{1, 1})) << "announced while casting, not by paying";
    GameEventStorage again;
    ASSERT_TRUE(pay(p, spell, again).response.paid());

    for (const Server_Card *idol : idols) {
        ASSERT_EQ(arrow(p, spell, idol), Response::RespOk);
    }
    const int life = p->getLifeTotal();
    GameEventStorage resolved;
    ASSERT_EQ(resolve(p, spell, resolved), Response::RespOk);
    EXPECT_EQ(countOf(foe, ZoneNames::GRAVE, "Test Idol"), 3);
    EXPECT_EQ(p->getLifeTotal(), life + 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_EQ(countOf(foe, ZoneNames::TABLE, "Test Idol"), 3);
    EXPECT_EQ(p->getLifeTotal(), life);
}

TEST_F(T8673AnnouncedChoicesTest, CountsOfZeroDestroyOneArtifactForThePrintedCost)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *idol = put(players[1], "Test Idol");
    Server_Card *spell = cast(p, "Test Justice");
    ASSERT_EQ(amount(p, 0), Response::RespOk);
    ASSERT_EQ(amount(p, 0), Response::RespOk);
    setPool(p, "r", 5);
    GameEventStorage paying;
    ASSERT_TRUE(pay(p, spell, paying).response.paid());
    EXPECT_EQ(pool(p, "r"), 3);
    ASSERT_EQ(arrow(p, spell, idol), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(p, spell, resolved), Response::RespOk);
    EXPECT_EQ(countOf(players[1], ZoneNames::GRAVE, "Test Idol"), 1);
}

TEST_F(T8673AnnouncedChoicesTest, NothingIsPaidOrResolvedBeforeTheAnswer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Justice");
    setPool(p, "r", 5);
    GameEventStorage paying;
    EXPECT_FALSE(pay(p, spell, paying).response.paid());
    EXPECT_EQ(pool(p, "r"), 5);
    GameEventStorage resolved;
    EXPECT_NE(resolve(p, spell, resolved), Response::RespOk);
    EXPECT_EQ(countOf(p, ZoneNames::STACK, "Test Justice"), 1);
}

TEST_F(T8673AnnouncedChoicesTest, LeavingTheStackForgetsTheAnswers)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Justice");
    ASSERT_EQ(amount(p, 2), Response::RespOk);
    ASSERT_EQ(amount(p, 0), Response::RespOk);
    move(p, spell, ZoneNames::STACK, ZoneNames::HAND);
    ASSERT_EQ(countOf(p, ZoneNames::HAND, "Test Justice"), 1);
    Server_Card *again = cast(p, "Test Justice");
    EXPECT_TRUE(again->getAnnouncedCounts().isEmpty());
    EXPECT_NE(game->getPendingResolve(), nullptr) << "asked again";
}

TEST_F(T8673AnnouncedChoicesTest, ANumberFromTheRangeSplitsTheDamageAndUndoes)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *foe = players[1];
    Server_Card *ogre = put(foe, "Test Ogre");
    Server_Card *spell = cast(p, "Test Fire");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 6) << "0 to 5";
    EXPECT_EQ(pick(p, 6), Response::RespContextError);
    ASSERT_EQ(pick(p, 3), Response::RespOk);
    EXPECT_EQ(spell->getAnnouncedNumber(), 3);
    EXPECT_TRUE(spell->getAnnotation().contains("Announced: 3"));

    ASSERT_EQ(arrow(p, spell, ogre), Response::RespOk);
    const int life = foe->getLifeTotal();
    GameEventStorage resolved;
    ASSERT_EQ(resolve(p, spell, resolved), Response::RespOk);
    EXPECT_EQ(ogre->getDamage(), 3);
    EXPECT_EQ(foe->getLifeTotal(), life - 2);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_EQ(ogre->getDamage(), 0);
    EXPECT_EQ(foe->getLifeTotal(), life);
}

TEST_F(T8673AnnouncedChoicesTest, ACopiedSpellKeepsTheAnnouncedNumber)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *foe = players[1];
    Server_Card *ogre = put(foe, "Test Ogre");
    Server_Card *spell = cast(p, "Test Fire");
    ASSERT_EQ(pick(p, 3), Response::RespOk);
    ASSERT_EQ(arrow(p, spell, ogre), Response::RespOk);
    ASSERT_NE(cast(p, "Test Echo"), nullptr);
    Server_Card *echo = onStack(p, "Test Echo");
    ASSERT_NE(echo, nullptr);
    ASSERT_EQ(arrow(p, echo, spell), Response::RespOk);
    GameEventStorage echoed;
    ASSERT_EQ(resolve(p, echo, echoed), Response::RespOk);
    Server_Card *copy = onStack(p, "Test Fire", spell);
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(copy->getAnnouncedNumber(), 3);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the copy is not asked";

    const int life = foe->getLifeTotal();
    GameEventStorage resolved;
    ASSERT_EQ(resolve(p, copy, resolved), Response::RespOk);
    EXPECT_EQ(ogre->getDamage(), 3);
    EXPECT_EQ(foe->getLifeTotal(), life - 2);
}

TEST_F(T8673AnnouncedChoicesTest, ACopiedSpellKeepsTheAnnouncedCounts)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *idol = put(players[1], "Test Idol");
    put(players[1], "Test Idol");
    Server_Card *spell = cast(p, "Test Justice");
    ASSERT_EQ(amount(p, 0), Response::RespOk);
    ASSERT_EQ(amount(p, 1), Response::RespOk);
    ASSERT_EQ(arrow(p, spell, idol), Response::RespOk);
    ASSERT_NE(cast(p, "Test Echo"), nullptr);
    Server_Card *echo = onStack(p, "Test Echo");
    ASSERT_NE(echo, nullptr);
    ASSERT_EQ(arrow(p, echo, spell), Response::RespOk);
    GameEventStorage echoed;
    ASSERT_EQ(resolve(p, echo, echoed), Response::RespOk);
    Server_Card *copy = onStack(p, "Test Justice", spell);
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(copy->getAnnouncedCounts(), (QList<int>{0, 1}));
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the copy is not asked";
}

TEST_F(T8673AnnouncedChoicesTest, ALostQuestionIsAskedAgainWhenPaying)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Justice");
    ASSERT_EQ(amount(p, 1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage closing;
    game->closePrompt(Event_PromptClosed::CANCELLED, QString(), closing);
    ASSERT_EQ(game->getPendingResolve(), nullptr);

    setPool(p, "r", 4);
    GameEventStorage paying;
    const Paid paid = pay(p, spell, paying);
    EXPECT_FALSE(paid.response.paid());
    EXPECT_TRUE(paid.hasIssueContaining("announce")) << paid.response.DebugString();
    EXPECT_EQ(pool(p, "r"), 4);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "asked again";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts);
    ASSERT_EQ(amount(p, 0), Response::RespOk);
    EXPECT_EQ(spell->getAnnouncedCounts(), (QList<int>{1, 0})) << "the answered count is kept";
    GameEventStorage again;
    EXPECT_TRUE(pay(p, spell, again).response.paid());
    EXPECT_EQ(pool(p, "r"), 0);
}

TEST_F(T8673AnnouncedChoicesTest, UnequalCountsChargeAndDestroyByWhichCostWasPaid)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *foe = players[1];
    Server_Card *first = put(foe, "Test Idol");
    Server_Card *second = put(foe, "Test Idol");
    Server_Card *spell = cast(p, "Test Justice");
    ASSERT_EQ(amount(p, 0), Response::RespOk);
    ASSERT_EQ(amount(p, 1), Response::RespOk);
    EXPECT_TRUE(spell->getAnnotation().contains("Announced (1 R): 0")) << spell->getAnnotation().toStdString();
    EXPECT_TRUE(spell->getAnnotation().contains("Announced (1 G): 1")) << spell->getAnnotation().toStdString();
    setPool(p, "r", 2);
    setPool(p, "g", 2);
    GameEventStorage paying;
    ASSERT_TRUE(pay(p, spell, paying).response.paid());
    EXPECT_EQ(pool(p, "r") + pool(p, "g"), 0) << "{1}{R} plus {1}{G}";
    ASSERT_EQ(arrow(p, spell, first), Response::RespOk);
    ASSERT_EQ(arrow(p, spell, second), Response::RespOk);
    const int life = p->getLifeTotal();
    GameEventStorage resolved;
    ASSERT_EQ(resolve(p, spell, resolved), Response::RespOk);
    EXPECT_EQ(countOf(foe, ZoneNames::GRAVE, "Test Idol"), 2);
    EXPECT_EQ(p->getLifeTotal(), life + 1);
}

TEST_F(T8673AnnouncedChoicesTest, ACountAboveTheLimitIsRefused)
{
    startGame();
    Server_Player *p = players[0];
    cast(p, "Test Justice");
    EXPECT_EQ(amount(p, 1001), Response::RespContextError);
    EXPECT_EQ(amount(p, 1000), Response::RespOk);
}

TEST_F(T8673AnnouncedChoicesTest, ANumberSpellIsNotPaidOrResolvedBeforeTheAnswer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Fire");
    setPool(p, "r", 6);
    GameEventStorage paying;
    const Paid paid = pay(p, spell, paying);
    EXPECT_FALSE(paid.response.paid());
    EXPECT_TRUE(paid.hasIssueContaining("announce")) << paid.response.DebugString();
    EXPECT_EQ(pool(p, "r"), 6);
    GameEventStorage resolved;
    EXPECT_NE(resolve(p, spell, resolved), Response::RespOk);
    EXPECT_EQ(countOf(p, ZoneNames::STACK, "Test Fire"), 1);
}

TEST_F(T8673AnnouncedChoicesTest, AutomationOffAsksNothing)
{
    startGame(false, false);
    Server_Card *spell = cast(players[0], "Test Justice");
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST(T8673AnnouncedChoicesParse, OnlyFormsTheServerCanRunAreAccepted)
{
    const auto face = [](const char *ability) {
        const QString script =
            QStringLiteral("Name:Test Parse\nManaCost:R\nTypes:Sorcery\nA:%1\nSVar:X:Count$ChosenNumber\n")
                .arg(QLatin1String(ability));
        return rules::CardScript::parse(script).faces.at(0);
    };
    const char *good = "SP$ DealDamage | AnnounceType$ ChooseNumber | Min$ 0 | Max$ 5 | ValidTgts$ Any | NumDmg$ X";
    EXPECT_TRUE(rules::castNumberRange(face(good)).has_value());
    for (const char *bad :
         {"SP$ DealDamage | AnnounceType$ ChooseNumber | Min$ 0 | Max$ X | ValidTgts$ Any | NumDmg$ X",
          "SP$ DealDamage | AnnounceType$ Color | Min$ 0 | Max$ 5 | ValidTgts$ Any | NumDmg$ X",
          "SP$ DealDamage | AnnounceType$ ChooseNumber | Min$ 6 | Max$ 5 | ValidTgts$ Any | NumDmg$ X",
          "AB$ DealDamage | Cost$ T | AnnounceType$ ChooseNumber | Min$ 0 | Max$ 5 | ValidTgts$ Any | NumDmg$ X"}) {
        EXPECT_FALSE(rules::castNumberRange(face(bad)).has_value()) << bad;
    }
}

// A face whose payment already carries a counted cost keeps its `Announce$` refused.
TEST(T8673AnnouncedChoicesParse, ACountedCostKeywordLeavesTheAnnounceRefused)
{
    for (const char *keyword : {"", "K:Kicker:G\n", "K:Multikicker:G\n", "K:Replicate:G\n"}) {
        QString script = QString::fromLatin1(kScripts[1][1]);
        script += QLatin1String(keyword);
        const rules::CardFace face = rules::CardScript::parse(script).faces.at(0);
        const auto support = rules::checkSupport(face);
        QStringList reasons = support.vetoReasons;
        for (const auto &ability : support.abilities) {
            reasons << ability.reasons;
        }
        if (qstrlen(keyword) == 0) {
            EXPECT_EQ(rules::announcedCosts(face).size(), 2);
            EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
        } else {
            EXPECT_TRUE(rules::announcedCosts(face).isEmpty()) << keyword;
            EXPECT_TRUE(reasons.contains(QStringLiteral("param:Destroy.Announce")))
                << keyword << ": " << reasons.join(",").toStdString();
        }
    }
}

/// The reasons the support check still gives for the real script @p file, or nothing without FORGE_CARDSFOLDER.
std::optional<QStringList> reasonsOf(const char *file)
{
    QFile f(QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER") + "/" + file);
    if (!f.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    QStringList reasons;
    for (const rules::CardFace &face : rules::CardScript::parse(QString::fromUtf8(f.readAll())).faces) {
        const auto support = rules::checkSupport(face);
        reasons << support.vetoReasons;
        for (const auto &ability : support.abilities) {
            reasons << ability.reasons;
        }
    }
    return reasons;
}

TEST(T8673AnnouncedChoicesParse, RealTargetCardsParseFully)
{
    for (const char *file : {"c/captain_america_first_avenger.txt", "n/nahiris_sacrifice.txt",
                             "p/primitive_justice.txt", "l/liquid_fire.txt"}) {
        const auto reasons = reasonsOf(file);
        if (!reasons) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        EXPECT_TRUE(reasons->isEmpty()) << file << ": " << reasons->join(",").toStdString();
    }
}

// Still manual: each needs a variable-count additional cost this slice does not build.
TEST(T8673AnnouncedChoicesParse, RealCardsThatStayManualNameWhy)
{
    for (const auto &[file, reason] : {std::pair{"e/explosive_singularity.txt", "param:DealDamage.Announce"},
                                       std::pair{"g/goblin_polka_band.txt", "param:Tap.Announce"}}) {
        const auto reasons = reasonsOf(file);
        if (!reasons) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        EXPECT_TRUE(reasons->contains(QLatin1String(reason))) << file << ": " << reasons->join(",").toStdString();
    }
}

} // namespace
