/** @file t8_kw_panglacial_cast_in_search_test.cpp
 *  @brief Oath of Lieges: the player whose upkeep it is chooses a target opponent with more lands and may search
 * their own library for a basic land (DefinedPlayer$ / Chooser$ / TargetingPlayer$ TriggeredPlayer).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_move_card_struct.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_automation.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code links against one shared RNG handle (the deck is shuffled when the game starts).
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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wurm",
     "Name:Panglacial Wurm\nManaCost:5 G G\nTypes:Creature Wurm\nPT:9/5\nK:Trample\n"
     "K:While you're searching your library, you may cast CARDNAME from your library.\n"},
    {"tutor",
     "Name:Test Tutor\nManaCost:1 G\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Cost$ 1 G | Origin$ Library | Destination$ Hand | ChangeType$ Land | ChangeNum$ 1\n"},
    {"ctutor",
     "Name:Creature Tutor\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Cost$ 1 B | Origin$ Library | Destination$ Hand | ChangeType$ Creature | ChangeNum$ 1 | "
     "Mandatory$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Tutor", "main");
    deck.addCard("Creature Tutor", "main");
    deck.addCard("Panglacial Wurm", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class WurmTest : public ::testing::Test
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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

int inZone(Server_Player *p, const char *z, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

QList<int> ids(Server_Player *p, const char *z)
{
    QList<int> out;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        out.append(c->getId());
    }
    return out;
}

/// Answers the pending prompt with option @p index (-1: the option labelled yes / the first one) from @p who.
Response::ResponseCode answer(Server_Game *game, Server_Player *who, int index)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_option(index);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return who->cmdPromptResponse(cmd, rc, ges);
}

/// Player 0 has cast the tutor: it is on the stack and resolving it opens the search.
class WurmSearchTest : public WurmTest
{
protected:
    Server_Card *tutor = nullptr;

    void SetUp() override
    {
        WurmTest::SetUp();
        startGame();
        tutor = put(players[0], "Test Tutor", ZoneNames::STACK);
        ASSERT_NE(tutor, nullptr);
    }

    Response::ResponseCode resolveTutor()
    {
        GameEventStorage ges;
        return resolve(players[0], tutor, ges);
    }

    /// The option index whose label contains @p needle in the pending prompt, or -1.
    int optionWith(const QString &needle) const
    {
        const PromptSpec spec = game->getPendingResolve()->spec;
        for (int i = 0; i < spec.options.size(); ++i) {
            if (spec.options[i].label.contains(needle)) {
                return i;
            }
        }
        return -1;
    }
};

TEST(PanglacialWurmSupport, TheKeywordIsPartlyAutomatedNotUnknown)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kScripts[2][1])).faces[0]);
    const QList<rules::KeywordGap> gaps = rules::keywordGaps(rules::CardScript::parse(QString::fromLatin1(kScripts[2][1])).faces[0], s);
    ASSERT_EQ(gaps.size(), 1);
    EXPECT_EQ(gaps[0].code, QStringLiteral("manual:partly"));
}

TEST_F(WurmSearchTest, TheSearcherIsOfferedTheCastBeforeChoosing)
{
    ASSERT_EQ(resolveTutor(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_NE(optionWith("Cast Panglacial Wurm"), -1);
    EXPECT_NE(optionWith("Don't cast"), -1);
}

TEST_F(WurmSearchTest, TheOfferIsHiddenFromOpponents)
{
    ASSERT_EQ(resolveTutor(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.hidesAmounts);
}

TEST_F(WurmSearchTest, TheCastWurmIsNotAMandatoryCreatureSearchPick)
{
    Server_Card *ctutor = put(players[0], "Creature Tutor", ZoneNames::STACK);
    ASSERT_NE(ctutor, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ctutor, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(game, players[0], optionWith("Cast Panglacial Wurm")), Response::RespOk);
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 6) {
        ASSERT_EQ(answer(game, players[0], 0), Response::RespOk);
    }
    EXPECT_EQ(inZone(players[0], ZoneNames::STACK, "Panglacial Wurm"), 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Bear") >= 1, true);
}

TEST_F(WurmSearchTest, CastingPutsTheWurmOnTheStackAndTheSearchResumes)
{
    ASSERT_EQ(resolveTutor(), Response::RespOk);
    const auto rcast = answer(game, players[0], optionWith("Cast Panglacial Wurm"));
    ASSERT_EQ(rcast, Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the search carries on with its pick";
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 6) {
        ASSERT_EQ(answer(game, players[0], 0), Response::RespOk);
    }
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Forest") >= 1, true);
    EXPECT_EQ(inZone(players[0], ZoneNames::STACK, "Panglacial Wurm"), 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::DECK, "Panglacial Wurm"), 0);
}

TEST_F(WurmSearchTest, DecliningLeavesTheWurmInTheLibrary)
{
    ASSERT_EQ(resolveTutor(), Response::RespOk);
    ASSERT_EQ(answer(game, players[0], optionWith("Don't cast")), Response::RespOk);
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 6) {
        ASSERT_EQ(answer(game, players[0], 0), Response::RespOk);
    }
    EXPECT_EQ(inZone(players[0], ZoneNames::STACK, "Panglacial Wurm"), 0);
    EXPECT_EQ(inZone(players[0], ZoneNames::DECK, "Panglacial Wurm"), 1);
}

TEST_F(WurmSearchTest, UndoPutsTheWurmBackInTheLibrary)
{
    const QList<int> before = ids(players[0], ZoneNames::DECK);
    ASSERT_EQ(resolveTutor(), Response::RespOk);
    ASSERT_EQ(answer(game, players[0], optionWith("Cast Panglacial Wurm")), Response::RespOk);
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 6) {
        ASSERT_EQ(answer(game, players[0], 0), Response::RespOk);
    }
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::STACK, "Panglacial Wurm"), 0);
    EXPECT_EQ(ids(players[0], ZoneNames::DECK), before);
}

TEST_F(WurmSearchTest, NoOfferWithoutTheKeywordInTheLibrary)
{
    // The Wurm is in hand, not the library: nothing to cast, the search goes straight to its pick.
    put(players[0], "Panglacial Wurm", ZoneNames::HAND);
    ASSERT_EQ(resolveTutor(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(optionWith("Cast Panglacial Wurm"), -1);
}

} // namespace
