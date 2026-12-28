/** @file t8_090_shared_target_keys_withtotalcmc_test.cpp
 *  @brief `WithTotalCMC$`: the summed mana value bound on a picked set of cards (ChangeZone, Dig, Play).
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"imp", "Name:Test Imp\nManaCost:B\nTypes:Creature Imp\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"beast", "Name:Test Beast\nManaCost:2 G\nTypes:Creature Beast\nPT:3/3\n"},
    {"pick",
     "Name:Test Pick\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | "
     "Destination$ Battlefield | ChangeNum$ 2 | WithTotalCMC$ 3 | Hidden$ True | ChangeType$ Creature.YouOwn\n"},
    {"dig", "Name:Test Dig\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 3 | ChangeNum$ 2 | Optional$ True | "
            "ChangeValid$ Creature | WithTotalCMC$ 3 | DestinationZone$ Battlefield | RestRandomOrder$ True\n"},
    {"search", "Name:Test Search\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
               "Destination$ Battlefield | ChangeNum$ 2 | WithTotalCMC$ 3 | Hidden$ True | ChangeType$ Creature\n"},
    {"spark", "Name:Test Spark\nManaCost:R\nTypes:Creature Wisp\nPT:1/1\n"},
    {"zap", "Name:Test Zap\nManaCost:1 R\nTypes:Creature Wisp\nPT:1/1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:2 R\nTypes:Creature Wisp\nPT:1/1\n"},
    {"cast", "Name:Test Cast\nManaCost:B\nTypes:Sorcery\nA:SP$ Play | Valid$ Card.YouOwn | ValidSA$ Spell | "
             "WithTotalCMC$ 3 | ValidZone$ Hand | Amount$ 2 | WithoutManaCost$ True | Optional$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Imp", "Test Bear", "Test Beast", "Test Pick", "Test Dig", "Test Spark", "Test Zap",
                             "Test Bolt", "Test Cast", "Test Search"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(QString::fromLatin1(name), "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard(QStringLiteral("Test Bear"), "main");
    }
    return deck.writeToString_Native().toStdString();
}

class WithTotalCmcTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *target = zone(player, to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                QSet<const Server_Card *> before;
                for (const Server_Card *each : target->getCards()) {
                    before.insert(each);
                }
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, target, 0, 0), Response::RespOk);
                for (Server_Card *each : target->getCards()) {
                    if (!before.contains(each)) {
                        return each;
                    }
                }
                return nullptr;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Leaves only @p keep in the library: every other card goes to the graveyard.
    static void keepOnlyInLibrary(Server_Player *player, const QSet<QString> &keep)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *grave = zone(player, ZoneNames::GRAVE);
        for (Server_Card *card : QList<Server_Card *>(deck->getCards())) {
            if (keep.contains(card->getName())) {
                continue;
            }
            CardToMove move;
            move.set_card_id(int(deck->getCards().indexOf(card)));
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, grave, 0, 0), Response::RespOk);
        }
    }

    /// The reason of a RESOLVE_REFUSED notice in @p ges, for diagnosing a failed resolve.
    static std::string refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return notice.reason();
                }
            }
        }
        return {};
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, const QList<unsigned> &options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static QList<unsigned> optionsNamed(const Event_PromptRequest &request, const QStringList &names)
    {
        QList<unsigned> out;
        for (const QString &name : names) {
            bool found = false;
            for (int i = 0; i < request.prompt().options_size(); ++i) {
                if (QString::fromStdString(request.prompt().options(i).label()) == name) {
                    out.append(unsigned(i));
                    found = true;
                    break;
                }
            }
            EXPECT_TRUE(found) << name.toStdString();
        }
        return out;
    }

    static int inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name;
        }
        return n;
    }
};

TEST_F(WithTotalCmcTest, GraveyardPickWithinLimitMovesAndOverLimitRefuses)
{
    startGame();
    Server_Player *p = players[0];
    put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    put(p, QStringLiteral("Test Beast"), ZoneNames::GRAVE);
    Server_Card *spell = put(p, QStringLiteral("Test Pick"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);

    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage promptEvents;
    ASSERT_EQ(p->cmdResolveCard(resolveCmd, rc, promptEvents), Response::RespOk) << refusalOf(promptEvents);
    const Event_PromptRequest request = requestOf(promptEvents);
    ASSERT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(request.prompt().max(), 2u);
    GameEventStorage done;
    ASSERT_EQ(answer(p, request.prompt().prompt_id(),
                     optionsNamed(request, {QStringLiteral("Test Imp"), QStringLiteral("Test Bear")}), done),
              Response::RespOk);
    EXPECT_EQ(inZone(p, ZoneNames::TABLE, QStringLiteral("Test Imp")), 1);
    EXPECT_EQ(inZone(p, ZoneNames::TABLE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(inZone(p, ZoneNames::TABLE, QStringLiteral("Test Beast")), 0);

    // Over the limit: nothing moves and the answer is refused.
    startGame();
    p = players[0];
    put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    put(p, QStringLiteral("Test Beast"), ZoneNames::GRAVE);
    spell = put(p, QStringLiteral("Test Pick"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    resolveCmd.set_card_id(spell->getId());
    GameEventStorage prompt2;
    ASSERT_EQ(p->cmdResolveCard(resolveCmd, rc, prompt2), Response::RespOk);
    const Event_PromptRequest request2 = requestOf(prompt2);
    ASSERT_EQ(request2.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    GameEventStorage refused;
    EXPECT_NE(answer(p, request2.prompt().prompt_id(),
                     optionsNamed(request2, {QStringLiteral("Test Bear"), QStringLiteral("Test Beast")}), refused),
              Response::RespOk);
    EXPECT_EQ(inZone(p, ZoneNames::TABLE, QStringLiteral("Test Bear")), 0);
    EXPECT_EQ(inZone(p, ZoneNames::TABLE, QStringLiteral("Test Beast")), 0);
    EXPECT_EQ(inZone(p, ZoneNames::GRAVE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(inZone(p, ZoneNames::GRAVE, QStringLiteral("Test Beast")), 1);
}

TEST_F(WithTotalCmcTest, DigWithinLimitMovesChosenCards)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, QStringLiteral("Test Dig"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    put(p, QStringLiteral("Test Imp"), ZoneNames::HAND);
    put(p, QStringLiteral("Test Bear"), ZoneNames::HAND);
    put(p, QStringLiteral("Test Beast"), ZoneNames::HAND);
    keepOnlyInLibrary(p, {QStringLiteral("Test Imp"), QStringLiteral("Test Bear"), QStringLiteral("Test Beast")});

    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage promptEvents;
    ASSERT_EQ(p->cmdResolveCard(resolveCmd, rc, promptEvents), Response::RespOk) << refusalOf(promptEvents);
    const Event_PromptRequest request = requestOf(promptEvents);
    ASSERT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    const QList<unsigned> picks = optionsNamed(request, {QStringLiteral("Test Imp"), QStringLiteral("Test Bear")});
    ASSERT_EQ(picks.size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(p, request.prompt().prompt_id(), picks, done), Response::RespOk);
    EXPECT_EQ(inZone(p, ZoneNames::TABLE, QStringLiteral("Test Imp")), 1);
    EXPECT_EQ(inZone(p, ZoneNames::TABLE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(inZone(p, ZoneNames::TABLE, QStringLiteral("Test Beast")), 0);
}

TEST_F(WithTotalCmcTest, PlayWithinLimitCastsChosenSpells)
{
    startGame();
    Server_Player *p = players[0];
    Server_CardZone *hand = zone(p, ZoneNames::HAND);
    while (!hand->getCards().isEmpty()) { // only the three test cards stay in hand
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage ges;
        ASSERT_EQ(p->moveCard(ges, hand, {&move}, zone(p, ZoneNames::DECK), 0, 0), Response::RespOk);
    }
    put(p, QStringLiteral("Test Spark"), ZoneNames::HAND);
    put(p, QStringLiteral("Test Zap"), ZoneNames::HAND);
    put(p, QStringLiteral("Test Bolt"), ZoneNames::HAND);
    Server_Card *spell = put(p, QStringLiteral("Test Cast"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int before = zone(p, ZoneNames::HAND)->getCards().size();

    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage promptEvents;
    ASSERT_EQ(p->cmdResolveCard(resolveCmd, rc, promptEvents), Response::RespOk) << refusalOf(promptEvents);
    Event_PromptRequest request = requestOf(promptEvents);
    if (request.prompt().kind() == ServerInfo_Prompt::CONFIRM) {
        GameEventStorage afterConfirm;
        ASSERT_EQ(answer(p, request.prompt().prompt_id(), {0}, afterConfirm), Response::RespOk);
        request = requestOf(afterConfirm);
    }
    ASSERT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(request.prompt().max(), 2u);
    const QList<unsigned> picks = optionsNamed(request, {QStringLiteral("Test Spark"), QStringLiteral("Test Zap")});
    ASSERT_EQ(picks.size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(p, request.prompt().prompt_id(), picks, done), Response::RespOk);
    EXPECT_LT(zone(p, ZoneNames::HAND)->getCards().size(), before);
    EXPECT_EQ(inZone(p, ZoneNames::HAND, QStringLiteral("Test Bolt")), 1);
}

TEST_F(WithTotalCmcTest, LibrarySearchOverLimitIsRefusedAndWithinLimitMoves)
{
    for (const bool overLimit : {false, true}) {
        startGame();
        Server_Player *p = players[0];
        Server_Card *spell = put(p, QStringLiteral("Test Search"), ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        keepOnlyInLibrary(p, {QStringLiteral("Test Imp"), QStringLiteral("Test Bear"), QStringLiteral("Test Beast")});
        Command_ResolveCard resolveCmd;
        resolveCmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage promptEvents;
        ASSERT_EQ(p->cmdResolveCard(resolveCmd, rc, promptEvents), Response::RespOk) << refusalOf(promptEvents);
        const Event_PromptRequest request = requestOf(promptEvents);
        ASSERT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
        GameEventStorage done;
        if (overLimit) {
            EXPECT_NE(answer(p, request.prompt().prompt_id(),
                             optionsNamed(request, {QStringLiteral("Test Bear"), QStringLiteral("Test Beast")}), done),
                      Response::RespOk);
            EXPECT_EQ(inZone(p, ZoneNames::TABLE, QStringLiteral("Test Beast")), 0);
        } else {
            ASSERT_EQ(answer(p, request.prompt().prompt_id(),
                             optionsNamed(request, {QStringLiteral("Test Imp"), QStringLiteral("Test Bear")}), done),
                      Response::RespOk);
            EXPECT_EQ(inZone(p, ZoneNames::TABLE, QStringLiteral("Test Imp")), 1);
            EXPECT_EQ(inZone(p, ZoneNames::TABLE, QStringLiteral("Test Bear")), 1);
        }
        delete game;
        game = nullptr;
    }
}

} // namespace
