/** @file t8_481_names_a_permanent_has_already_chosen_test.cpp
 *  @brief ExcludeChosen: a permanent keeps every name it has chosen, and each new NameCard prompt drops the names
 *  already chosen. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wolf", "Name:Test Wolf\nManaCost:1 G\nTypes:Creature Wolf\nPT:2/2\n"},
    {"boar", "Name:Test Boar\nManaCost:1 G\nTypes:Creature Boar\nPT:2/2\n"},
    // NameCard abilities: a plain six-name list, then two that name a real card and play a copy of it or conjure it.
    {"namer", "Name:Test Namer\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ NameCard | Cost$ T | Defined$ You | ChooseFromList$ Alpha One,Beta Two,Gamma Three,"
              "Delta Four,Epsilon Five,Zeta Six | ExcludeChosen$ True\n"
              "A:AB$ NameCard | Cost$ T | Defined$ You | ChooseFromList$ Test Bear,Test Wolf,Test Boar | "
              "ExcludeChosen$ True | SubAbility$ DBCast\n"
              "SVar:DBCast:DB$ Play | CopyFromChosenName$ True | WithoutManaCost$ True\n"
              "A:AB$ NameCard | Cost$ T | Defined$ You | ChooseFromList$ Test Bear,Test Wolf,Test Boar | "
              "ExcludeChosen$ True | SubAbility$ DBMake\n"
              "SVar:DBMake:DB$ MakeCard | Name$ ChosenName | Zone$ Hand | Conjure$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 36; ++i) {
        deck.addCard(i < 8 ? "Test Namer" : i < 20 ? "Test Bear" : "Test Wolf", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class NamesTest : public ::testing::Test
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

    /// Activates ability @p index of @p card (untapping it first) and resolves its stack object.
    Response::ResponseCode run(Server_Card *card, int index, GameEventStorage &ges)
    {
        card->setTapped(false);
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage activated;
        const Response::ResponseCode code = players[0]->cmdActivateAbility(cmd, rc, activated);
        if (code != Response::RespOk || zone(players[0], ZoneNames::STACK)->getCards().isEmpty()) {
            return code;
        }
        Command_ResolveCard resolveCmd;
        resolveCmd.set_card_id(zone(players[0], ZoneNames::STACK)->getCards().last()->getId());
        return players[0]->cmdResolveCard(resolveCmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// The keys of the pending prompt's options, in the order they are shown.
    QStringList offered() const
    {
        QStringList keys;
        if (const auto *pending = game->getPendingResolve()) {
            for (const PromptOption &option : pending->spec.options) {
                keys.append(option.key);
            }
        }
        return keys;
    }

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

rules::ChooseSpec specOf(const char *link)
{
    return rules::ChooseSpec::parse(rules::ScriptAbility::parse(QString::fromLatin1(link)));
}

} // namespace

// The parser reads ExcludeChosen on an activated ability's fixed list: the permanent is there to keep the names.
TEST(NamesSupport, ExcludeChosenIsReadOnAnActivatedAbility)
{
    const rules::ChooseSpec spec =
        specOf("AB$ NameCard | Defined$ You | ChooseFromList$ Alpha One,Beta Two | ExcludeChosen$ True");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_TRUE(spec.excludeChosen);
    EXPECT_EQ(spec.options, (QStringList{"Alpha One", "Beta Two"}));

    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\n"
                       "A:AB$ NameCard | Cost$ T | Defined$ You | ChooseFromList$ Alpha One,Beta Two | "
                       "ExcludeChosen$ True\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities.first().supported) << support.abilities.first().reasons.join(',').toStdString();
}

// Without a permanent keeping a list there is nothing to exclude: a spell, a sub-ability (whose chain may be a
// spell's), a typed name and a random pick stay manual, as before.
TEST(NamesSupport, ExcludeChosenStaysManualWithoutAPermanentList)
{
    EXPECT_TRUE(specOf("SP$ NameCard | ChooseFromList$ A,B | ExcludeChosen$ True")
                    .reasons.contains("choose:name-excludechosen"));
    EXPECT_TRUE(specOf("DB$ NameCard | ChooseFromList$ A,B | ExcludeChosen$ True")
                    .reasons.contains("choose:name-excludechosen"));
    EXPECT_TRUE(
        specOf("AB$ NameCard | ValidCards$ Card | ExcludeChosen$ True").reasons.contains("choose:name-excludechosen"));
    EXPECT_TRUE(specOf("AB$ NameCard | AtRandom$ True | ChooseFromList$ A,B | ExcludeChosen$ True")
                    .reasons.contains("choose:name-excludechosen"));
    // ExcludeChosen$ False excludes nothing and is not a reason.
    EXPECT_TRUE(specOf("AB$ NameCard | ChooseFromList$ A,B | ExcludeChosen$ False").reasons.isEmpty());
}

TEST_F(NamesTest, TheSecondActivationDoesNotOfferTheFirstName)
{
    startGame();
    Server_Card *namer = put(players[0], "Test Namer");
    ASSERT_NE(namer, nullptr);
    GameEventStorage first;
    ASSERT_EQ(run(namer, 0, first), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(offered().size(), 6);
    GameEventStorage chosen;
    ASSERT_EQ(answer(0, chosen), Response::RespOk);
    EXPECT_EQ(namer->getChosenName(), QStringLiteral("Alpha One"));
    EXPECT_EQ(namer->getChosenNames(), QStringList{"Alpha One"});

    GameEventStorage second;
    ASSERT_EQ(run(namer, 0, second), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    const QStringList left = offered();
    EXPECT_EQ(left.size(), 5);
    EXPECT_FALSE(left.contains(QStringLiteral("Alpha One")));
    EXPECT_EQ(left.first(), QStringLiteral("Beta Two")); // the list keeps the script's order
    GameEventStorage done;
    EXPECT_EQ(answer(0, done), Response::RespOk);
    EXPECT_EQ(namer->getChosenNames(), (QStringList{"Alpha One", "Beta Two"}));
}

TEST_F(NamesTest, AfterEveryNameIsChosenTheAbilityDoesNothingAndAsksNothing)
{
    startGame();
    Server_Card *namer = put(players[0], "Test Namer");
    ASSERT_NE(namer, nullptr);
    for (int i = 0; i < 6; ++i) {
        GameEventStorage ges;
        ASSERT_EQ(run(namer, 0, ges), Response::RespOk) << i;
        if (pendingId() != 0u) {
            GameEventStorage done;
            ASSERT_EQ(answer(0, done), Response::RespOk) << i;
        }
    }
    ASSERT_EQ(namer->getChosenNames().size(), 6);
    const QString last = namer->getChosenName();
    ASSERT_FALSE(last.isEmpty());

    // The seventh activation has no options left: no prompt, no change.
    GameEventStorage seventh;
    EXPECT_EQ(run(namer, 0, seventh), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(namer->getChosenName(), last);
    EXPECT_EQ(namer->getChosenNames().size(), 6);
}

// Issue #2806: with every name chosen, a later step must not fall back to the last name and offer it again.
TEST_F(NamesTest, AfterEveryNameIsChosenNoMoreCopiesAreOffered)
{
    startGame();
    Server_Card *namer = put(players[0], "Test Namer");
    ASSERT_NE(namer, nullptr);
    for (int i = 0; i < 3; ++i) {
        GameEventStorage ges;
        ASSERT_EQ(run(namer, 1, ges), Response::RespOk) << i;
        if (pendingId() != 0u) {
            GameEventStorage done;
            ASSERT_EQ(answer(0, done), Response::RespOk) << i;
        }
    }
    ASSERT_EQ(namer->getChosenNames().size(), 3);
    const auto stackSize = [this] { return zone(players[0], ZoneNames::STACK)->getCards().size(); };
    const auto before = stackSize();

    GameEventStorage fourth;
    EXPECT_EQ(run(namer, 1, fourth), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(stackSize(), before) << "no copy of the last name is offered, and the ability leaves the stack";
    EXPECT_EQ(namer->getChosenNames().size(), 3);
}

// Issue #2806: with every name chosen there is no card to conjure, and nothing to make by hand either.
TEST_F(NamesTest, AfterEveryNameIsChosenNoCardIsConjured)
{
    startGame();
    Server_Card *namer = put(players[0], "Test Namer");
    ASSERT_NE(namer, nullptr);
    const auto handSize = [this] { return zone(players[0], ZoneNames::HAND)->getCards().size(); };
    const auto atStart = handSize();
    for (int i = 0; i < 3; ++i) {
        GameEventStorage ges;
        ASSERT_EQ(run(namer, 2, ges), Response::RespOk) << i;
        if (pendingId() != 0u) {
            GameEventStorage done;
            ASSERT_EQ(answer(0, done), Response::RespOk) << i;
        }
    }
    ASSERT_EQ(namer->getChosenNames().size(), 3);
    const auto before = handSize();
    ASSERT_EQ(before, atStart + 3) << "each of the three names is conjured";

    GameEventStorage fourth;
    EXPECT_EQ(run(namer, 2, fourth), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty()) << "nothing is left to resolve by hand";
    EXPECT_EQ(handSize(), before);

    // Nothing was conjured, so undoing this resolve takes no card away.
    GameEventStorage undone;
    EXPECT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(handSize(), before);
    EXPECT_EQ(namer->getChosenNames().size(), 3);
}

TEST_F(NamesTest, UndoGivesTheNameBack)
{
    startGame();
    Server_Card *namer = put(players[0], "Test Namer");
    ASSERT_NE(namer, nullptr);
    GameEventStorage first;
    ASSERT_EQ(run(namer, 0, first), Response::RespOk);
    GameEventStorage chosen;
    ASSERT_EQ(answer(0, chosen), Response::RespOk);
    ASSERT_EQ(namer->getChosenNames(), QStringList{"Alpha One"});

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(namer->getChosenName().isEmpty());
    EXPECT_TRUE(namer->getChosenNames().isEmpty());

    GameEventStorage again;
    ASSERT_EQ(run(namer, 0, again), Response::RespOk);
    EXPECT_EQ(offered().size(), 6);
    EXPECT_TRUE(offered().contains(QStringLiteral("Alpha One")));
}

TEST_F(NamesTest, LeavingAndReturningResetsTheList)
{
    startGame();
    Server_Card *namer = put(players[0], "Test Namer");
    ASSERT_NE(namer, nullptr);
    GameEventStorage first;
    ASSERT_EQ(run(namer, 0, first), Response::RespOk);
    GameEventStorage chosen;
    ASSERT_EQ(answer(0, chosen), Response::RespOk);
    ASSERT_EQ(namer->getChosenNames(), QStringList{"Alpha One"});

    CardToMove move;
    move.set_card_id(namer->getId());
    GameEventStorage moved;
    ASSERT_EQ(players[0]->moveCard(moved, zone(players[0], ZoneNames::TABLE), {&move},
                                   zone(players[0], ZoneNames::HAND), 0, 0),
              Response::RespOk);
    Server_Card *back = put(players[0], "Test Namer");
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(back->getChosenNames().isEmpty());
    GameEventStorage again;
    ASSERT_EQ(run(back, 0, again), Response::RespOk);
    EXPECT_EQ(offered().size(), 6);
}

TEST_F(NamesTest, TwoPermanentsKeepSeparateLists)
{
    startGame();
    Server_Card *first = put(players[0], "Test Namer");
    Server_Card *second = put(players[0], "Test Namer");
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(first, second);

    GameEventStorage a;
    ASSERT_EQ(run(first, 0, a), Response::RespOk);
    GameEventStorage chosen;
    ASSERT_EQ(answer(0, chosen), Response::RespOk);
    ASSERT_EQ(first->getChosenNames(), QStringList{"Alpha One"});

    GameEventStorage b;
    ASSERT_EQ(run(second, 0, b), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(offered().size(), 6); // the other permanent's choice is not its own
    EXPECT_TRUE(offered().contains(QStringLiteral("Alpha One")));
    EXPECT_TRUE(second->getChosenNames().isEmpty());
    GameEventStorage done;
    EXPECT_EQ(answer(3, done), Response::RespOk);
    EXPECT_EQ(second->getChosenNames(), QStringList{"Delta Four"});
    EXPECT_EQ(first->getChosenNames(), QStringList{"Alpha One"});
}

TEST_F(NamesTest, TheNameCountsEvenWhenTheCopyIsNotCast)
{
    startGame();
    Server_Card *namer = put(players[0], "Test Namer");
    ASSERT_NE(namer, nullptr);
    GameEventStorage first;
    ASSERT_EQ(run(namer, 1, first), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage chosen;
    ASSERT_EQ(answer(0, chosen), Response::RespOk); // Test Bear
    // The ability put a copy of the named card on the stack; nobody cast it.
    bool copyOnStack = false;
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        copyOnStack = copyOnStack || card->getName() == QStringLiteral("Test Bear");
    }
    EXPECT_TRUE(copyOnStack);
    EXPECT_EQ(namer->getChosenNames(), QStringList{"Test Bear"});

    // The next activation does not offer it again.
    GameEventStorage second;
    ASSERT_EQ(run(namer, 1, second), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_FALSE(offered().contains(QStringLiteral("Test Bear")));
    EXPECT_EQ(offered(), (QStringList{"Test Wolf", "Test Boar"}));
    GameEventStorage done;
    EXPECT_EQ(answer(0, done), Response::RespOk);
    EXPECT_EQ(namer->getChosenNames(), (QStringList{"Test Bear", "Test Wolf"}));
}
