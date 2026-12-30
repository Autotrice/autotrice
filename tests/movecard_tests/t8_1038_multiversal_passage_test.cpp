/** @file t8_1038_multiversal_passage_test.cpp
 *  @brief t8-1038: Multiversal Passage, a ChooseType ETB replacement with a Tap UnlessCost PayLife follow-up.
 *         The support check reads the real Forge script; the runtime tests use a made-up copy.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// `RNG_Abstract *rng` is defined once for the grouped movecard suite by movecard_rng.cpp.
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

const char *kPassageHead =
    "Name:%1\nManaCost:no cost\nTypes:Land Forest\n"
    "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBChooseBasic | "
    "ReplacementResult$ Updated\n"
    "SVar:DBChooseBasic:DB$ ChooseType | ETB$ True | Type$ Basic Land | SubAbility$ DBTap\n";
const char *kPassageStatic =
    "S:Mode$ Continuous | AffectedDefined$ Self | AddType$ ChosenType | RemoveLandTypes$ True\n";

QString passage(const QString &name, const QString &tapLine)
{
    return QString::fromLatin1(kPassageHead).arg(name) + tapLine + QString::fromLatin1(kPassageStatic);
}

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Passage", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81038MultiversalPassageTest : public ::testing::Test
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
        const QString payTap = "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | "
                               "UnlessPayer$ You\n";
        server.library.addScript("p/test_passage.txt", passage("Test Passage", payTap));
        server.library.addScript("p/test_passage_plain.txt",
                                 passage("Test Passage Plain", "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self\n"));
        server.library.addScript("p/test_passage_mana.txt",
                                 passage("Test Passage Mana", "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | "
                                                              "UnlessCost$ 1 | UnlessPayer$ You\n"));
        server.library.addScript("p/test_passage_reveal.txt",
                                 passage("Test Passage Reveal", "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | "
                                                                "UnlessCost$ Reveal<1/Island> | UnlessPayer$ You\n"));
        server.library.addScript("p/test_passage_opp.txt",
                                 passage("Test Passage Opp", "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | "
                                                             "UnlessCost$ PayLife<2> | UnlessPayer$ Opponent\n"));
        server.library.addScript("p/test_passage_nodefined.txt",
                                 passage("Test Passage NoDefined", "SVar:DBTap:DB$ Tap | ETB$ True | "
                                                                   "UnlessCost$ PayLife<2> | UnlessPayer$ You\n"));
        server.library.addScript("p/test_passage_nopayer.txt",
                                 passage("Test Passage NoPayer", "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | "
                                                                 "UnlessCost$ PayLife<2>\n"));
        server.library.addScript("i/island.txt",
                                 "Name:Island\nTypes:Basic Land Island\nA:AB$ Mana | Cost$ T | Produced$ U\n");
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    /// Moves a @p name card from the deck to the battlefield with a client's move, so the enter replacements run.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = nullptr;
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size() && !inHand; ++i) {
            if (cards[i]->getName() == name) {
                CardToMove one;
                one.set_card_id(i);
                const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&one}, zone(player, ZoneNames::HAND), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
                    inHand = before.contains(card) ? inHand : card;
                }
            }
        }
        if (!inHand) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return inHand;
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    Response::ResponseCode chooseType(const QString &type, GameEventStorage &ges)
    {
        const int option = pendingOptionIndex(game, type);
        EXPECT_GE(option, 0) << type.toStdString();
        return answer(static_cast<unsigned>(option), ges);
    }

    Response::ResponseCode tapForMana(Server_Card *card, GameEventStorage &ges)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        return players[0]->cmdTapForMana(cmd, rc, ges);
    }

    /// Enters a Test Passage and answers the type prompt; the pay-life prompt (when any) is left open.
    Server_Card *enterChoosing(const QString &type)
    {
        Server_Card *land = enter(players[0], QStringLiteral("Test Passage"));
        EXPECT_NE(land, nullptr);
        EXPECT_NE(pendingId(), 0u) << "the basic land type is asked for as it enters";
        GameEventStorage ges;
        EXPECT_EQ(chooseType(type, ges), Response::RespOk);
        return land;
    }

    static const rules::CardFace &faceOf(Server_Game *, ScriptedServer &server, const char *name)
    {
        const auto found = server.library.find(QString::fromLatin1(name));
        EXPECT_TRUE(found) << name;
        return found.script->faces.first();
    }
};

TEST_F(T81038MultiversalPassageTest, TheRealMultiversalPassageIsSupported)
{
    const QString text = realScript("m/multiversal_passage.txt");
    if (text.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("m/multiversal_passage.txt", text);
    const auto found = server.library.find(QStringLiteral("Multiversal Passage"));
    ASSERT_TRUE(found);
    const rules::CardFace &face = found.script->faces.first();
    EXPECT_TRUE(rules::EtbChooseSpec::parse(face).isReadable());
    const rules::FaceSupport support = rules::checkSupport(face);
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(' ').toStdString();
    EXPECT_FALSE(support.etbVetoed) << support.vetoReasons.join(' ').toStdString();
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(' ').toStdString();
}

TEST_F(T81038MultiversalPassageTest, ATapFollowUpWithoutAPayLifeCostStaysManual)
{
    for (const char *name : {"Test Passage Plain", "Test Passage Mana", "Test Passage Reveal", "Test Passage Opp",
                             "Test Passage NoDefined", "Test Passage NoPayer"}) {
        const rules::CardFace &face = faceOf(game, server, name);
        EXPECT_FALSE(rules::EtbChooseSpec::parse(face).isReadable()) << name;
        const rules::FaceSupport support = rules::checkSupport(face);
        EXPECT_TRUE(support.vetoed) << name;
        EXPECT_TRUE(rules::EtbChooseSpec::parse(face).unsupported.contains(QStringLiteral("etbchoose:subability")))
            << name;
    }
}

TEST_F(T81038MultiversalPassageTest, PayingTheLifeLeavesItUntappedAndTheLandIsTheChosenBasic)
{
    startGame();
    Server_Card *land = enterChoosing(QStringLiteral("Island"));
    EXPECT_EQ(land->getChosenType(), QStringLiteral("Island"));
    ASSERT_NE(pendingId(), 0u) << "then the life is offered";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    EXPECT_FALSE(land->getTapped());
    GameEventStorage ges;
    ASSERT_EQ(answer(0, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 38);

    // The mana is the real discriminator: the Island's U arrives and the Forest's G does not (the pool check on g
    // alone would also pass if the counter were absent).
    GameEventStorage tapGes;
    ASSERT_EQ(tapForMana(land, tapGes), Response::RespOk);
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(pool(players[0], QStringLiteral("u")), 1);
    EXPECT_LE(pool(players[0], QStringLiteral("g")), 0) << "the printed Forest type's mana ability was lost (CR 305.7)";
    const QStringList types = serverrules::factsOf(server.library, land, true).types;
    // factsOf reads card state, not the ability list; the lost Forest mana is covered by the pool checks above.
    EXPECT_TRUE(types.contains(QStringLiteral("Land")));
    EXPECT_TRUE(types.contains(QStringLiteral("Island"))) << "the land is the chosen basic type";
    EXPECT_FALSE(types.contains(QStringLiteral("Forest"))) << "the printed Forest type is lost (CR 305.7)";
}

TEST_F(T81038MultiversalPassageTest, DecliningTheLifeEntersTapped)
{
    startGame();
    Server_Card *land = enterChoosing(QStringLiteral("Island"));
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage ges;
    ASSERT_EQ(answer(1, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(land->getChosenType(), QStringLiteral("Island"));
}

TEST_F(T81038MultiversalPassageTest, AtOneLifeTheLifeCannotBePaidAndItEntersTapped)
{
    startGame();
    GameEventStorage ges;
    players[0]->changeLife(-39, ges);
    ASSERT_EQ(players[0]->getLifeTotal(), 1);
    Server_Card *land = enterChoosing(QStringLiteral("Island"));
    EXPECT_EQ(pendingId(), 0u) << "no pay prompt when 2 life can't be paid";
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 1);
}

TEST_F(T81038MultiversalPassageTest, UndoRefundsTheLifeThatWasPaid)
{
    startGame();
    Server_Card *land = enterChoosing(QStringLiteral("Island"));
    GameEventStorage ges;
    ASSERT_EQ(answer(0, ges), Response::RespOk);
    ASSERT_EQ(players[0]->getLifeTotal(), 38);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_FALSE(land->getTapped());
}

} // namespace
