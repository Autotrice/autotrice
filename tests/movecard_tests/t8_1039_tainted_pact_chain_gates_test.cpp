/** @file t8_1039_tainted_pact_chain_gates_test.cpp
 *  @brief t8-1039: Tainted Pact's chain gates read inside its repeat pass (the CheckName gate on the exiled card, the
 *         empty-library check after the Dig). The real card script, plus made-up scripts for the refusals.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <deque>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

const char *const kTaintedPact =
    "Name:Tainted Pact\nManaCost:1 B\nTypes:Instant\n"
    "A:SP$ Repeat | RepeatSubAbility$ DBRepeat | RepeatCheckSVar$ TaintedCheck | RepeatSVarCompare$ EQ0 | "
    "RepeatDefined$ Imprinted | RepeatPresent$ Card.sharesNameWith Remembered | RepeatCompare$ EQ0 | "
    "SubAbility$ DBCleanup | StackDescription$ SpellDescription | SpellDescription$ Exile the top card of your library. "
    "You may put that card into your hand unless it has the same name as another card exiled this way. Repeat this "
    "process until you put a card into your hand or you exile two cards with the same name, whichever comes first.\n"
    "SVar:DBRepeat:DB$ Bookkeeping | RememberObjects$ Imprinted | SubAbility$ DBForget\n"
    "SVar:DBForget:DB$ Cleanup | ClearImprinted$ True | SubAbility$ DBExile\n"
    "SVar:DBExile:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | Imprint$ True | "
    "SubAbility$ DBReturnToHand\n"
    "SVar:DBReturnToHand:DB$ ChangeZone | ConditionCheckSVar$ CheckName | ConditionSVarCompare$ EQ0 | Origin$ Exile | "
    "Destination$ Hand | Defined$ Imprinted | Optional$ True | SubAbility$ LibraryCheck\n"
    "SVar:LibraryCheck:DB$ StoreSVar | SVar$ TaintedCheck | Type$ Number | Expression$ 1 | ConditionCheckSVar$ X | "
    "ConditionSVarCompare$ EQ0\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True | SubAbility$ DBReset\n"
    "SVar:DBReset:DB$ StoreSVar | SVar$ TaintedCheck | Type$ Number | Expression$ 0\n"
    "SVar:TaintedCheck:Count$ValidHand Card.IsImprinted\n"
    "SVar:CheckName:Imprinted$Valid Card.sharesNameWith Remembered\n"
    "SVar:X:Count$ValidLibrary Card.YouOwn\n";

/// The support reasons of the first ability of @p text.
QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList{QStringLiteral("no-ability")} : s.abilities[0].reasons;
}


class QuietRng : public RNG_Abstract
{
public:
    std::deque<int> queue; ///< the next results, front first; the low end once it runs out
    unsigned int rand(int min, int) override
    {
        if (queue.empty()) {
            return static_cast<unsigned int>(min);
        }
        const int next = queue.front();
        queue.pop_front();
        return static_cast<unsigned int>(next);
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"elk", "Name:Test Elk\nManaCost:1 G\nTypes:Creature Elk\nPT:2/2\n"},
    {"wolf", "Name:Test Wolf\nManaCost:1 G\nTypes:Creature Wolf\nPT:2/2\n"},
    {"owl", "Name:Test Owl\nManaCost:1 U\nTypes:Creature Bird\nPT:1/1\n"},
    // forge-cards t/tainted_pact.txt, as written
    {"tainted pact", kTaintedPact},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Tainted Pact", "main");
    for (const char *name : {"Test Elk", "Test Elk", "Test Wolf", "Test Owl"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TaintedPactFixture : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
    }

    /// Puts the named library cards on top of @p player's library, the first name on top.
    void stackLibrary(Server_Player *player, const QStringList &names)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (qsizetype n = names.size() - 1; n >= 0; --n) {
            const QList<Server_Card *> cards = deck->getCards();
            int at = -1;
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == names[n] && (at < 0 || i > at)) {
                    at = i; // the deepest copy, so a name stacked twice takes two different cards
                }
            }
            ASSERT_GE(at, 0) << names[n].toStdString();
            CardToMove move;
            move.set_card_id(at);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, 0, 0), Response::RespOk);
        }
    }

    /// Moves every library card of @p player but the top @p keep to the graveyard.
    void thinLibrary(Server_Player *player, int keep)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        while (deck->getCards().size() > keep) {
            CardToMove move;
            move.set_card_id(int(deck->getCards().size()) - 1);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, zone(player, ZoneNames::GRAVE), 0, 0), Response::RespOk);
        }
    }

    static QStringList names(Server_CardZone *z)
    {
        QStringList out;
        for (const Server_Card *c : z->getCards()) {
            out << c->getName();
        }
        return out;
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
};

} // namespace

/// Answers the pending prompt with @p option (0 is yes / pay).
#define ANSWER(player, option)                                                                                         \
    do {                                                                                                               \
        const PendingResolve *pending = game->getPendingResolve();                                                     \
        ASSERT_NE(pending, nullptr);                                                                                   \
        Command_PromptResponse response;                                                                               \
        response.set_prompt_id(pending->promptId);                                                                     \
        if (pending->spec.kind == PromptSpec::PickCards) {                                                             \
            for (int each = 0; each < pending->spec.min; ++each) {                                                     \
                response.add_option(each);                                                                             \
            }                                                                                                          \
        } else {                                                                                                       \
            response.add_option(option);                                                                               \
        }                                                                                                              \
        GameEventStorage answerEvents;                                                                                 \
        ResponseContainer answerRc(0);                                                                                 \
        ASSERT_EQ((player)->cmdPromptResponse(response, answerRc, answerEvents), Response::RespOk);                    \
        answerEvents.sendToGame(game);                                                                                 \
    } while (false)

TEST(T81039TaintedPactSupport, RealScriptIsAutomated)
{
    const QStringList reasons = reasonsOf(QString::fromLatin1(kTaintedPact));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST_F(TaintedPactFixture, FirstCardTakenEndsTheLoop)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Elk", "Test Wolf"});
    const qsizetype handBefore = zone(p, ZoneNames::HAND)->getCards().size();
    Server_Card *spell = put(p, "Tainted Pact", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ANSWER(p, 0); // take the Elk
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore + 1);
    EXPECT_TRUE(names(zone(p, ZoneNames::HAND)).contains(QStringLiteral("Test Elk")));
    EXPECT_TRUE(zone(p, ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_EQ(names(zone(p, ZoneNames::DECK)).value(0), QStringLiteral("Test Wolf"));
}

/// The same pass with its Bookkeeping link gone: the CheckName gate reads a remembered set that no link of the pass
/// (or of the resolve) makes, so it comes from outside the pass and the card stays manual.
TEST(T81039TaintedPactSupport, GateOnOutsideMemoryStaysManual)
{
    QString text = QString::fromLatin1(kTaintedPact);
    text.replace(QStringLiteral("SVar:DBRepeat:DB$ Bookkeeping | RememberObjects$ Imprinted | SubAbility$ DBForget"),
                 QStringLiteral("SVar:DBRepeat:DB$ Cleanup | ClearImprinted$ True | SubAbility$ DBExile"));
    ASSERT_NE(text, QString::fromLatin1(kTaintedPact));
    const QStringList reasons = reasonsOf(text);
    EXPECT_FALSE(reasons.isEmpty());
    EXPECT_TRUE(std::any_of(reasons.cbegin(), reasons.cend(),
                            [](const QString &r) { return r.startsWith(QLatin1String("condition:")); }))
        << reasons.join(',').toStdString();
}
