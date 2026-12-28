/** @file t8_carry_replacement_draw_empty_library_test.cpp
 *  @brief Draw replaced while the library is empty by a mandatory graveyard return, then LosesGame when nothing came
 *         back (Out of the Tombs). The body is read as a supported draw-replacement chain.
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
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
const char *kTombs =
    "Name:Test Tombs\nManaCost:2 B\nTypes:Enchantment\n"
    "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.YouOwn | PresentZone$ Library | "
    "PresentCompare$ EQ0 | ReplaceWith$ Reanimate\n"
    "SVar:Reanimate:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Creature.YouOwn | "
    "ChangeNum$ 1 | Mandatory$ True | SelectPrompt$ Choose a creature card | Hidden$ True | RememberChanged$ True | "
    "SubAbility$ DBLoseGame\n"
    "SVar:DBLoseGame:DB$ LosesGame | Defined$ You | ConditionDefined$ Remembered | ConditionPresent$ Card | "
    "ConditionCompare$ EQ0 | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

bool supported(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    const rules::CardFace &face = script.faces[0];
    if (face.replacements.isEmpty()) {
        return false;
    }
    return rules::ReplacementSpec::parse(face, face.replacements.first()).bodySupported(face);
}
} // namespace

TEST(T8DrawEmptyLibraryReplacement, ReanimateThenLoseGameBodyIsSupported)
{
    EXPECT_TRUE(supported(kTombs));
}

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

class QuietUi : public Server_AbstractUserInterface
{
public:
    QuietUi(Server *server, const ServerInfo_User &info) : Server_AbstractUserInterface(server)
    {
        setUserInfo(info);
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_PromptRequest::ext)) {
                const auto &req = event.GetExtension(Event_PromptRequest::ext);
                if (req.prompt().options_size() > 0) {
                    prompts.append(req);
                }
            }
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QList<Event_PromptRequest> prompts;
    QList<Event_GameLogNotice> notices;
};

class ScriptedServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

class T8EmptyLibraryDrawTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room *room = nullptr;
    ServerInfo_User users[2];
    QuietUi *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("tombs", kTombs);
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        server.library.addScript("cantrip", "Name:Test Cantrip\nManaCost:U\nTypes:Sorcery\n"
                                            "A:SP$ Draw | Defined$ You | NumCards$ 1\n");
        server.library.addScript("cantrip2", "Name:Test Double\nManaCost:U\nTypes:Sorcery\n"
                                             "A:SP$ Draw | Defined$ You | NumCards$ 3\n");
        room = new Server_Room(0, 0, "Main", "", "", "", false, "", {}, &server);
        server.addRoom(room);
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUi(&server, users[i]);
        }
        DeckList deck;
        for (const char *name : {"Test Tombs", "Test Bear", "Test Cantrip", "Test Double"}) {
            deck.addCard(name, "main");
        }
        for (int i = 0; i < 20; ++i) {
            deck.addCard("Forest", "main");
        }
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
        game = new Server_Game(config, room);
        room->addGame(game);
        for (int i = 0; i < 2; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            Command_DeckSelect cmd;
            cmd.set_deck(deck.writeToString_Native().toStdString());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        game->setActivePhase(3);
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    Server_CardZone *zone(const char *name) const
    {
        return players[0]->getZones().value(name, nullptr);
    }
    int size(const char *name) const
    {
        return static_cast<int>(zone(name)->getCards().size());
    }

    Server_Card *put(const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(players[0]->moveCard(ges, zone(from), {&move}, zone(to), 0, 0), Response::RespOk);
                    for (Server_Card *moved : zone(to)->getCards()) {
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

    Response::ResponseCode resolve(Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        const auto code = players[0]->cmdResolveCard(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Answers the newest prompt of `ui` with the first option; false when none is pending.
    bool answerFirst(int ui)
    {
        if (uis[ui]->prompts.isEmpty()) {
            return false;
        }
        const Event_PromptRequest req = uis[ui]->prompts.takeLast();
        Command_PromptResponse reply;
        reply.set_prompt_id(req.prompt().prompt_id());
        reply.add_option(0);
        GameEventStorage ges;
        EXPECT_EQ(players[ui]->cmdPromptResponse(reply, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return true;
    }

    void emptyLibrary()
    {
        GameEventStorage ges;
        ASSERT_EQ(players[0]->drawCards(ges, size(ZoneNames::DECK)), Response::RespOk);
        ASSERT_EQ(size(ZoneNames::DECK), 0);
    }
};
} // namespace

TEST_F(T8EmptyLibraryDrawTest, DrawReturnsACreatureFromTheGraveyardAndUndoPutsItBack)
{
    put("Test Tombs", ZoneNames::TABLE);
    Server_Card *bear = put("Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put("Test Cantrip", ZoneNames::STACK);
    emptyLibrary();
    const int handBefore = size(ZoneNames::HAND);
    const int tableBefore = size(ZoneNames::TABLE);

    GameEventStorage ges;
    ASSERT_EQ(resolve(spell, ges), Response::RespOk);
    while (answerFirst(0)) {
    }
    EXPECT_EQ(size(ZoneNames::HAND), handBefore); // the draw was replaced
    EXPECT_EQ(size(ZoneNames::TABLE), tableBefore + 1);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_TRUE(uis[1]->prompts.isEmpty()); // no concede offer: a creature came back

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(size(ZoneNames::TABLE), tableBefore);
    EXPECT_EQ(size(ZoneNames::GRAVE), 1);
}

TEST_F(T8EmptyLibraryDrawTest, DrawWithNoCreatureInTheGraveyardOffersTheConcede)
{
    put("Test Tombs", ZoneNames::TABLE);
    Server_Card *spell = put("Test Cantrip", ZoneNames::STACK);
    emptyLibrary();
    const int handBefore = size(ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(spell, ges), Response::RespOk);
    EXPECT_EQ(size(ZoneNames::HAND), handBefore);
    bool asked = !uis[1]->prompts.isEmpty() || !uis[0]->prompts.isEmpty();
    for (const auto *item : ges.getGameEventList()) {
        asked = asked || item->getGameEvent().HasExtension(Event_PromptRequest::ext);
    }
    EXPECT_TRUE(asked);
    EXPECT_FALSE(players[0]->getConceded());
}

// CR 121.2: each draw from an empty library is replaced on its own, so a multi-card draw that runs the library dry
// is not planned against one unmodified graveyard; it stays manual and nothing is moved.
TEST_F(T8EmptyLibraryDrawTest, MultiCardDrawFromAnEmptyLibraryIsLeftToThePlayer)
{
    put("Test Tombs", ZoneNames::TABLE);
    Server_Card *bear = put("Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put("Test Double", ZoneNames::STACK);
    emptyLibrary();
    const int handBefore = size(ZoneNames::HAND);
    const int tableBefore = size(ZoneNames::TABLE);

    GameEventStorage ges;
    resolve(spell, ges);
    while (answerFirst(0)) {
    }
    EXPECT_EQ(size(ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(ZoneNames::TABLE), tableBefore);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(T8EmptyLibraryDrawTest, MultiCardDrawThatEmptiesTheLibraryMidDrawIsLeftToThePlayer)
{
    put("Test Tombs", ZoneNames::TABLE);
    Server_Card *bear = put("Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put("Test Double", ZoneNames::STACK);
    GameEventStorage drain;
    ASSERT_EQ(players[0]->drawCards(drain, size(ZoneNames::DECK) - 1), Response::RespOk);
    ASSERT_EQ(size(ZoneNames::DECK), 1);
    const int tableBefore = size(ZoneNames::TABLE);

    GameEventStorage ges;
    resolve(spell, ges);
    while (answerFirst(0)) {
    }
    EXPECT_EQ(size(ZoneNames::TABLE), tableBefore);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));
}
