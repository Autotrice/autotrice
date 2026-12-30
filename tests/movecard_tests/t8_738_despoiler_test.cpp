// t8-738 (Ulamog's Despoiler shape): a `Static$ True` ChangesZone line on the permanent itself whose chain pays an
// optional exile-to-graveyard cost and then puts counters on it. The server offers it as the permanent enters and
// reuses the cost-choice prompt. Scripts are made-up cards, plus the real one when FORGE_CARDSFOLDER is set.

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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

const char *kEatsExile =
    "Name:Test Eater\nManaCost:6\nTypes:Creature Eldrazi\nPT:5/5\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Static$ True | "
    "Execute$ TrigPut | TriggerDescription$ As CARDNAME enters, you may put two cards your opponents own from exile "
    "into their owners' graveyards. If you do, it enters with four +1/+1 counters on it.\n"
    "SVar:TrigPut:AB$ PutCounter | Cost$ ExiledMoveToGrave<2/Card.OppOwn/card an opponent owns> | Defined$ Self | "
    "CounterType$ P1P1 | CounterNum$ 4\n";

const char *kScripts[][2] = {
    {"eater", kEatsExile},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Eater", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}
} // namespace

TEST(T8738Despoiler, TheAsEntersCostLineHasNoReason)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kEatsExile));
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(",").toStdString();
    for (const rules::AbilitySupport &a : support.abilities) {
        EXPECT_TRUE(a.supported) << a.reasons.join(",").toStdString();
    }
}

TEST(T8738Despoiler, TheRealCardHasNoReason)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/u/ulamogs_despoiler.txt");
    if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const rules::FaceSupport support =
        rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(f.readAll())).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &a : support.abilities) {
        reasons.append(a.reasons);
    }
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8738Despoiler, ALineThatAsksSomethingElseStaysRefused)
{
    // The same line with a chain that does more than put counters on the permanent is not this shape.
    QString text = QString::fromUtf8(kEatsExile);
    text.replace(QStringLiteral("Defined$ Self"), QStringLiteral("ValidTgts$ Creature"));
    const rules::CardScript script = rules::CardScript::parse(text);
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    bool any = !support.vetoReasons.isEmpty();
    for (const rules::AbilitySupport &a : support.abilities) {
        any = any || !a.supported;
    }
    EXPECT_TRUE(any);
}

class DespoilerTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    /// The Eater enters the battlefield from the hand by a move command.
    Server_Card *enterEater()
    {
        Server_Card *card = place(players[0], QStringLiteral("Test Eater"), ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        EXPECT_EQ(send(players[0], command), Response::RespOk);
        return zone(players[0], ZoneNames::TABLE)->getCard(card->getId());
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

    void resolveOffer()
    {
        ASSERT_EQ(offers(players[0]).size(), 1);
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(offers(players[0])[0]->getId());
        ASSERT_EQ(send(players[0], command), Response::RespOk);
        for (int guard = 0; guard < 6 && game->getPendingResolve() != nullptr; ++guard) {
            const PendingResolve *pending = game->getPendingResolve();
            Command_PromptResponse response;
            response.set_prompt_id(pending->promptId);
            response.add_option(0);
            auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
            GameEventStorage ges;
            ResponseContainer rc(0);
            ASSERT_EQ(responder->cmdPromptResponse(response, rc, ges), Response::RespOk);
            ges.sendToGame(game);
        }
        EXPECT_EQ(game->getPendingResolve(), nullptr);
    }

    void undoOne()
    {
        Command_UndoResolve undo;
        GameEventStorage ges;
        ResponseContainer rc(0);
        EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    }

    static int counters(const Server_Card *card)
    {
        int total = 0;
        for (int n : card->getCounters()) {
            total += n;
        }
        return total;
    }
};

TEST_F(DespoilerTest, PaysTwoOpponentExileCardsAndGetsFourCountersThenUndoes)
{
    startGame();
    place(players[1], QStringLiteral("Test Bear"), ZoneNames::EXILE);
    place(players[1], QStringLiteral("Test Bear"), ZoneNames::EXILE);
    const int exile = zone(players[1], ZoneNames::EXILE)->getCards().size();
    const int grave = zone(players[1], ZoneNames::GRAVE)->getCards().size();
    Server_Card *eater = enterEater();
    ASSERT_NE(eater, nullptr);
    EXPECT_EQ(counters(eater), 0);
    resolveOffer();
    eater = zone(players[0], ZoneNames::TABLE)->getCard(eater->getId());
    ASSERT_NE(eater, nullptr);
    EXPECT_EQ(counters(eater), 4);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), exile - 2);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), grave + 2);
    undoOne();
    eater = zone(players[0], ZoneNames::TABLE)->getCard(eater->getId());
    ASSERT_NE(eater, nullptr);
    EXPECT_EQ(counters(eater), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), exile);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), grave);
}

TEST_F(DespoilerTest, TooFewOpponentExileCardsMeansNothingToPay)
{
    startGame();
    place(players[1], QStringLiteral("Test Bear"), ZoneNames::EXILE);
    const int exile = zone(players[1], ZoneNames::EXILE)->getCards().size();
    Server_Card *eater = enterEater();
    ASSERT_NE(eater, nullptr);
    if (!offers(players[0]).isEmpty()) {
        resolveOffer();
    }
    eater = zone(players[0], ZoneNames::TABLE)->getCard(eater->getId());
    ASSERT_NE(eater, nullptr);
    EXPECT_EQ(counters(eater), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), exile);
}
