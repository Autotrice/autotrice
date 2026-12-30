// t8-738-p2 (Vodalian War Machine shape): a `Static$ True` AbilityCast line on the permanent itself remembers the
// cards tapped to pay for the ability (`TriggeredSpellAbility>TappedCards`), read later as `IsRemembered`.

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
// The global `RNG_Abstract *rng` is defined once in movecard_rng.cpp (grouped build), not here.
#include <libcockatrice/rules/card_script.h>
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

const char *kWall =
    "Name:Test Wall\nManaCost:1 U U\nTypes:Creature Wall\nPT:0/4\nK:Defender\n"
    "T:Mode$ AbilityCast | ValidCard$ Card.Self | Static$ True | Execute$ TrigStore\n"
    "SVar:TrigStore:DB$ Bookkeeping | RememberObjects$ TriggeredSpellAbility>TappedCards\n"
    "A:AB$ Pump | Cost$ tapXType<1/Merfolk> | Defined$ Self | NumAtt$ +2 | NumDef$ +1\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | Execute$ TrigDestroy\n"
    "SVar:TrigDestroy:DB$ DestroyAll | ValidCards$ Merfolk.IsRemembered | SubAbility$ DBCleanup\n"
    "T:Mode$ Phase | Phase$ Cleanup | TriggerZones$ Battlefield | Execute$ DBCleanup | Static$ True\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

// A static AbilityCast line that remembers the tapped cards but also names the kind of ability (`hasTapCost`).
const char *kTapper =
    "Name:Test Tapper\nManaCost:2\nTypes:Artifact\n"
    "T:Mode$ AbilityCast | ValidCard$ Card.Self | ValidSA$ Activated.hasTapCost | Static$ True | Execute$ TrigStore\n"
    "SVar:TrigStore:DB$ Bookkeeping | RememberObjects$ TriggeredSpellAbility>TappedCards\n"
    "A:AB$ Pump | Cost$ T tapXType<1/Merfolk> | Defined$ Self | NumAtt$ +2 | NumDef$ +1\n";

// A permanent with the remembering line whose own ability taps nothing.
const char *kPlain = "Name:Test Plain\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ AbilityCast | ValidCard$ Card.Self | Static$ True | Execute$ TrigStore\n"
                     "SVar:TrigStore:DB$ Bookkeeping | RememberObjects$ TriggeredSpellAbility>TappedCards\n"
                     "A:AB$ Pump | Cost$ 0 | Defined$ Self | NumAtt$ +2 | NumDef$ +1\n";

// The same tap cost with nothing that remembers the tapped cards.
const char *kForgetful = "Name:Test Forgetful\nManaCost:2\nTypes:Artifact Creature Wall\nPT:0/4\n"
                         "A:AB$ Pump | Cost$ tapXType<1/Merfolk> | Defined$ Self | NumAtt$ +2 | NumDef$ +1\n";

const char *kScripts[][2] = {
    {"forgetful", kForgetful},
    {"gain", "Name:Test Gain\nManaCost:0\nTypes:Sorcery\nA:SP$ GainLife | Cost$ 0 | Defined$ You | LifeAmount$ 3\n"},
    {"tapper", kTapper},
    {"plain", kPlain},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"wall", kWall},
    {"merfolk", "Name:Test Merfolk\nManaCost:U\nTypes:Creature Merfolk\nPT:1/1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Wall", "Test Merfolk", "Test Tapper", "Test Plain", "Test Forgetful", "Test Gain",
                             "Vodalian War Machine"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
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
    int x = -1; ///< the X to pay; negative sends none
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class WarMachineTest : public ::testing::Test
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

    void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
        game->offerTriggers(ges); // what the command runner does after a move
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
        if (p.x >= 0) {
            cmd.set_x(p.x);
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Activates ability 0 of @p source with pay_cost and the given X; returns the token on the stack (or null).
    static Server_Card *activate(Server_Player *player, const Server_Card *source, int x, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        if (x >= 0) { // unused here
            cmd.set_x(x);
        }
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const auto notices = noticesOf(ges, Event_GameLogNotice::ABILITY_ACTIVATED);
        return notices.isEmpty() ? nullptr : zone(player, ZoneNames::STACK)->getCard(notices.first().card_id());
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

QStringList reasonsOf(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &a : support.abilities) {
        reasons.append(a.reasons);
    }
    return reasons;
}

/// Pays the pending tap pick with @p creature.
void answerPick(Server_Game *game, Server_Player *p, const Server_Card *creature)
{
    ASSERT_NE(game->getPendingResolve(), nullptr);
    game->markCommandStart(); // what the command runner does at the start of a command
    GameEventStorage answerEvents;
    ASSERT_EQ(
        p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(creature->getId())}, answerEvents),
        Response::RespOk);
    game->runStaticOffers(answerEvents, false); // what the command runner does at the end of a command
}

/// Why the last undo of mana in @p ges was refused; empty when it was not.
QString undoRefusal(const GameEventStorage &ges)
{
    const auto notices = noticesOf(ges, Event_GameLogNotice::UNDO_MANA_FAILED);
    return notices.isEmpty() ? QString() : QString::fromStdString(notices.last().reason());
}

int activationsThisTurn(const Server_Game *game)
{
    return int(game->getTurnHistory()->activations.size());
}

} // namespace

TEST(T8738WarMachineSupport, TheTappedCardsLineHasNoReason)
{
    const QStringList reasons = reasonsOf(QString::fromUtf8(kWall));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8738WarMachineSupport, AnotherAbilityListFormStaysRefused)
{
    QString text = QString::fromUtf8(kWall);
    text.replace(QStringLiteral("TappedCards"), QStringLiteral("SacrificedCards"));
    EXPECT_FALSE(reasonsOf(text).isEmpty());
}

TEST(T8738WarMachineSupport, TheRealCardHasNoReason)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/v/vodalian_war_machine.txt");
    if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const QStringList reasons = reasonsOf(QString::fromUtf8(f.readAll()));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST_F(WarMachineTest, TheTappedMerfolkAreRememberedWhenTheCostIsPaid)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *wall = put(p, "Test Wall");
    Server_Card *merfolk = put(p, "Test Merfolk");
    ASSERT_NE(wall, nullptr);
    ASSERT_NE(merfolk, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, wall, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(wall->isRememberedKnown()); // the cost is not paid yet
    answerPick(game, p, merfolk);
    EXPECT_TRUE(merfolk->getTapped());
    EXPECT_TRUE(wall->isRememberedKnown());
    ASSERT_EQ(wall->getRememberedCards().size(), 1);
    EXPECT_EQ(wall->getRememberedCards().first(), merfolk);
    const int changesBefore = wall->getZoneChanges();
    move(p, wall, ZoneNames::TABLE, ZoneNames::GRAVE);
    // What it knew as it died stays for the dies trigger. Reading it in a DestroyAll selector is not supported yet,
    // so that offer is refused (resolve by hand) and the Merfolk is never destroyed on a guess.
    const auto departed = wall->departedMemoryAt(changesBefore);
    ASSERT_TRUE(departed.has_value());
    ASSERT_EQ(departed->cards.size(), 1);
    EXPECT_EQ(departed->cards.first(), merfolk);
    EXPECT_EQ(merfolk->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(WarMachineTest, UndoOfThePaymentWithdrawsTheMemory)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *wall = put(p, "Test Wall");
    Server_Card *merfolk = put(p, "Test Merfolk");
    ASSERT_NE(wall, nullptr);
    ASSERT_NE(merfolk, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, wall, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    answerPick(game, p, merfolk);
    ASSERT_EQ(wall->getRememberedCards().size(), 1);
    GameEventStorage resolveUndo;
    ASSERT_EQ(undoResolve(p, resolveUndo), Response::RespOk); // the static line's own run goes first
    EXPECT_EQ(wall->getRememberedCards().size(), 0);
    EXPECT_FALSE(wall->isRememberedKnown());
    GameEventStorage undoEvents;
    ASSERT_EQ(undoMana(p, undoEvents), Response::RespOk);
    EXPECT_FALSE(merfolk->getTapped());
}

TEST_F(WarMachineTest, TheSecondNoteKeepsTheKindOfTheActivation)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *tapper = put(p, "Test Tapper");
    Server_Card *merfolk = put(p, "Test Merfolk");
    ASSERT_NE(tapper, nullptr);
    ASSERT_NE(merfolk, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, tapper, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    answerPick(game, p, merfolk);
    // `ValidSA$ Activated.hasTapCost` needs the activation's kinds, which the second note must carry.
    ASSERT_EQ(tapper->getRememberedCards().size(), 1);
    EXPECT_EQ(tapper->getRememberedCards().first(), merfolk);
}

TEST_F(WarMachineTest, AnAbilityThatTapsNothingOffersNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *plain = put(p, "Test Plain");
    ASSERT_NE(plain, nullptr);
    const int gapsBefore = game->gapRecorder().total();
    GameEventStorage ges;
    Server_Card *token = activate(p, plain, -1, ges);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(game->gapRecorder().total(), gapsBefore);
    int offers = 0;
    for (const Server_Card *c : zone(p, ZoneNames::STACK)->getCards()) {
        offers += (c != token && c->isOfferedTrigger()) ? 1 : 0;
    }
    EXPECT_EQ(offers, 0);
    EXPECT_EQ(plain->getRememberedCards().size(), 0);
}

TEST_F(WarMachineTest, UndoOfThePaymentWaitsForTheRunThatRememberedTheCards)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *wall = put(p, "Test Wall");
    Server_Card *merfolk = put(p, "Test Merfolk");
    ASSERT_NE(wall, nullptr);
    ASSERT_NE(merfolk, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, wall, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    answerPick(game, p, merfolk);
    ASSERT_EQ(wall->getRememberedCards().size(), 1);
    GameEventStorage early;
    EXPECT_NE(undoMana(p, early), Response::RespOk); // the memory run has to be undone first
    EXPECT_TRUE(merfolk->getTapped());
    EXPECT_EQ(wall->getRememberedCards().size(), 1);
    GameEventStorage resolveUndo;
    ASSERT_EQ(undoResolve(p, resolveUndo), Response::RespOk);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoMana(p, undoEvents), Response::RespOk);
    EXPECT_FALSE(merfolk->getTapped());
    EXPECT_EQ(wall->getRememberedCards().size(), 0);
}

// No static line reads the tapped cards here, so a later resolve is no reason to keep the payment.
TEST_F(WarMachineTest, UndoOfATapCostNothingRemembersWorksAfterAnotherResolve)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *source = put(p, "Test Forgetful");
    Server_Card *merfolk = put(p, "Test Merfolk");
    ASSERT_NE(source, nullptr);
    ASSERT_NE(merfolk, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, source, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    answerPick(game, p, merfolk);
    ASSERT_TRUE(merfolk->getTapped());
    Server_Card *gain = put(p, "Test Gain", ZoneNames::STACK);
    game->markCommandStart();
    GameEventStorage gainEvents;
    ASSERT_EQ(resolve(p, gain, gainEvents), Response::RespOk);
    ASSERT_TRUE(game->hasResolveHistory());

    GameEventStorage undoEvents;
    EXPECT_EQ(undoMana(p, undoEvents), Response::RespOk) << undoRefusal(undoEvents).toStdString();
    EXPECT_FALSE(merfolk->getTapped());
    EXPECT_TRUE(zone(p, ZoneNames::STACK)->getCards().contains(token));
    EXPECT_EQ(activationsThisTurn(game), 1);

    // Paid again, it is still the one activation.
    GameEventStorage againEvents;
    ASSERT_EQ(pay(p, token, againEvents).code, Response::RespOk);
    answerPick(game, p, merfolk);
    EXPECT_TRUE(merfolk->getTapped());
    EXPECT_EQ(activationsThisTurn(game), 1);
}

TEST_F(WarMachineTest, UndoOfATapCostNothingRemembersIsRefusedForItsOwnReason)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *source = put(p, "Test Forgetful");
    Server_Card *merfolk = put(p, "Test Merfolk");
    ASSERT_NE(source, nullptr);
    ASSERT_NE(merfolk, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, source, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    answerPick(game, p, merfolk);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(p, token, resolveEvents), Response::RespOk); // the ability itself
    GameEventStorage undoEvents;
    EXPECT_NE(undoMana(p, undoEvents), Response::RespOk);
    EXPECT_EQ(undoRefusal(undoEvents), QStringLiteral("the spell is no longer on the stack"));
    EXPECT_TRUE(merfolk->getTapped());
}

// Another permanent's remembering line does not hold a payment it did not read.
TEST_F(WarMachineTest, AWallThatDidNotReadThePaymentDoesNotHoldIt)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Wall"), nullptr);
    Server_Card *source = put(p, "Test Forgetful");
    Server_Card *merfolk = put(p, "Test Merfolk");
    ASSERT_NE(source, nullptr);
    ASSERT_NE(merfolk, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, source, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    answerPick(game, p, merfolk);
    game->markCommandStart();
    GameEventStorage gainEvents;
    ASSERT_EQ(resolve(p, put(p, "Test Gain", ZoneNames::STACK), gainEvents), Response::RespOk);
    GameEventStorage undoEvents;
    EXPECT_EQ(undoMana(p, undoEvents), Response::RespOk) << undoRefusal(undoEvents).toStdString();
    EXPECT_FALSE(merfolk->getTapped());
}

TEST_F(WarMachineTest, TheRealCardStillHoldsThePaymentItRemembered)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/v/vodalian_war_machine.txt");
    if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript(QStringLiteral("vodalian_war_machine"), QString::fromUtf8(f.readAll()));
    startGame();
    Server_Player *p = players[0];
    Server_Card *machine = put(p, "Vodalian War Machine");
    Server_Card *merfolk = put(p, "Test Merfolk");
    ASSERT_NE(machine, nullptr);
    ASSERT_NE(merfolk, nullptr);
    GameEventStorage ges;
    Server_Card *token = activate(p, machine, -1, ges);
    ASSERT_NE(token, nullptr);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, token, payEvents).code, Response::RespOk);
    answerPick(game, p, merfolk);
    ASSERT_EQ(machine->getRememberedCards().size(), 1);
    game->markCommandStart();
    GameEventStorage gainEvents;
    ASSERT_EQ(resolve(p, put(p, "Test Gain", ZoneNames::STACK), gainEvents), Response::RespOk);
    GameEventStorage early;
    EXPECT_NE(undoMana(p, early), Response::RespOk);
    EXPECT_TRUE(undoRefusal(early).contains(QStringLiteral("remembered the tapped cards")))
        << undoRefusal(early).toStdString();
    EXPECT_TRUE(merfolk->getTapped());
    EXPECT_EQ(machine->getRememberedCards().size(), 1);

    GameEventStorage gainUndo;
    ASSERT_EQ(undoResolve(p, gainUndo), Response::RespOk);
    GameEventStorage memoryUndo;
    ASSERT_EQ(undoResolve(p, memoryUndo), Response::RespOk);
    EXPECT_EQ(machine->getRememberedCards().size(), 0);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoMana(p, undoEvents), Response::RespOk) << undoRefusal(undoEvents).toStdString();
    EXPECT_FALSE(merfolk->getTapped());
    GameEventStorage againEvents;
    ASSERT_EQ(pay(p, token, againEvents).code, Response::RespOk);
    answerPick(game, p, merfolk);
    EXPECT_EQ(machine->getRememberedCards().size(), 1);
    EXPECT_EQ(activationsThisTurn(game), 1);
}
