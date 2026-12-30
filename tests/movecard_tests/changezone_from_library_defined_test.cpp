/** @file changezone_from_library_defined_test.cpp
 *  @brief Q2b: Defined moves out of the library and two-zone hidden picks (59 cards): Q2b: Defined moves out of the
 * library and two-zone hidden picks (59 cards) Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/3\n"},
    // the caster looks at three cards of their library, chooses one, and the next link moves it to their hand
    {"chosenpick", "Name:Test Chosenpick\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ PeekAndReveal | Defined$ You | PeekAmount$ 3 | NoReveal$ True | RememberPeeked$ True | "
                   "SubAbility$ PickOne\n"
                   "SVar:PickOne:DB$ ChooseCard | Defined$ You | Amount$ 1 | Choices$ Card.IsRemembered | "
                   "Mandatory$ True | ChoiceZone$ Library | SubAbility$ DBMove\n"
                   "SVar:DBMove:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Library | Destination$ Hand\n"},
    // the chosen library card goes onto the battlefield, imprinted on the spell
    {"chosenfield", "Name:Test Chosenfield\nManaCost:U\nTypes:Sorcery\n"
                    "A:SP$ PeekAndReveal | Defined$ You | PeekAmount$ 2 | NoReveal$ True | RememberPeeked$ True | "
                    "SubAbility$ PickOne\n"
                    "SVar:PickOne:DB$ ChooseCard | Defined$ You | Amount$ 1 | Choices$ Card.IsRemembered | "
                    "Mandatory$ True | ChoiceZone$ Library | SubAbility$ DBMove\n"
                    "SVar:DBMove:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Library | Destination$ Battlefield | "
                    "Imprint$ True\n"},
    // one pick across the caster's hand and graveyard, onto the battlefield
    {"twopick", "Name:Test Twopick\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ ChangeZone | Origin$ Hand,Graveyard | Destination$ Battlefield | ChangeType$ Creature | "
                "ChangeNum$ 1\n"},
    // one pick across the caster's hand and library, to exile
    {"handlib", "Name:Test Handlib\nManaCost:U\nTypes:Sorcery\n"
                "A:SP$ ChangeZone | Origin$ Hand,Library | Destination$ Exile | ChangeType$ Creature | "
                "ChangeNum$ 1\n"},
    // one pick across the caster's library and graveyard, into their hand
    {"libgrave", "Name:Test Libgrave\nManaCost:G\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Library,Graveyard | Destination$ Hand | ChangeType$ Creature | "
                 "ChangeNum$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Chosenpick", "Test Chosenfield", "Test Twopick", "Test Libgrave", "Test Handlib"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Ogre", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangezoneFromLibraryDefinedTest : public ::testing::Test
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
};

/// The prompt request the responder gets (with options), or the stripped copy the others get.
Event_PromptRequest requestOf(const GameEventStorage &ges, bool others = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == others) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

/// Why the resolve was refused, or an empty string.
QString refusalOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
            return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    return {};
}

QStringList namesIn(Server_Player *player, const char *name)
{
    QStringList out;
    for (const Server_Card *card : player->getZones().value(name)->getCards()) {
        out << card->getName();
    }
    out.sort();
    return out;
}

Response::ResponseCode answer(Server_Player *player, unsigned promptId, int option, GameEventStorage &ges)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(promptId);
    if (option >= 0) {
        cmd.add_option(option);
    }
    ResponseContainer rc(0);
    return player->cmdPromptResponse(cmd, rc, ges);
}

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

TEST_F(ChangezoneFromLibraryDefinedTest, ChosenCardLeavesTheLibraryAndUndoPutsItBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_CardZone *deck = zone(p, ZoneNames::DECK);
    CAST(spell, "Test Chosenpick", p);
    const int libraryBefore = deck->getCards().size();
    const QStringList handBefore = namesIn(p, ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest peek = requestOf(ges);
    ASSERT_TRUE(peek.has_prompt()) << "the peek is asked, not refused: " << refusalOf(ges).toStdString();
    GameEventStorage looked;
    ASSERT_EQ(answer(p, peek.prompt().prompt_id(), -1, looked), Response::RespOk);
    const Event_PromptRequest ask = requestOf(looked);
    ASSERT_TRUE(ask.has_prompt()) << "the library choice is asked, not refused: " << refusalOf(looked).toStdString();
    ASSERT_GT(ask.prompt().options_size(), 0);
    const QString picked = ask.prompt().options(0).label().c_str();
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), 0, done), Response::RespOk)
        << "error: " << refusalOf(done).toStdString();
    EXPECT_EQ(deck->getCards().size(), libraryBefore - 1);
    QStringList expected = handBefore;
    expected << picked;
    expected.sort();
    EXPECT_EQ(namesIn(p, ZoneNames::HAND), expected);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), libraryBefore);
    EXPECT_EQ(namesIn(p, ZoneNames::HAND), handBefore);
}

TEST_F(ChangezoneFromLibraryDefinedTest, ChosenCardGoesToTheBattlefieldImprintedOnTheSpell)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Chosenfield", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest peek = requestOf(ges);
    ASSERT_TRUE(peek.has_prompt()) << "the peek is asked, not refused: " << refusalOf(ges).toStdString();
    GameEventStorage looked;
    ASSERT_EQ(answer(p, peek.prompt().prompt_id(), -1, looked), Response::RespOk);
    const Event_PromptRequest ask = requestOf(looked);
    ASSERT_TRUE(ask.has_prompt());
    ASSERT_GT(ask.prompt().options_size(), 0);
    const QString picked = ask.prompt().options(0).label().c_str();
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), 0, done), Response::RespOk)
        << "error: " << refusalOf(done).toStdString();
    EXPECT_TRUE(namesIn(p, ZoneNames::TABLE).contains(picked));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_FALSE(namesIn(p, ZoneNames::TABLE).contains(picked));
}

TEST_F(ChangezoneFromLibraryDefinedTest, TwoZonePickOffersHandAndGraveyardAndUndoReturnsTheCard)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear", ZoneNames::HAND);
    put(p, "Test Ogre", ZoneNames::GRAVE);
    CAST(spell, "Test Twopick", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt()) << "the two-zone pick is asked, not refused: " << refusalOf(ges).toStdString();
    ASSERT_EQ(ask.prompt().options_size(), 2) << "the hand's and the graveyard's creature";
    QStringList offered;
    for (int i = 0; i < ask.prompt().options_size(); ++i) {
        offered << ask.prompt().options(i).label().c_str();
    }
    EXPECT_TRUE(offered.contains(QStringLiteral("Test Bear")));
    EXPECT_TRUE(offered.contains(QStringLiteral("Test Ogre")));
    const int ogreOption = int(offered.indexOf(QStringLiteral("Test Ogre")));
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), ogreOption, done), Response::RespOk)
        << "error: " << refusalOf(done).toStdString();
    EXPECT_TRUE(namesIn(p, ZoneNames::TABLE).contains(QStringLiteral("Test Ogre")));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_FALSE(namesIn(p, ZoneNames::TABLE).contains(QStringLiteral("Test Ogre")));
    EXPECT_TRUE(namesIn(p, ZoneNames::GRAVE).contains(QStringLiteral("Test Ogre")));
}

TEST_F(ChangezoneFromLibraryDefinedTest, LibraryPickIsShownToTheChooserOnly)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Ogre", ZoneNames::GRAVE);
    CAST(spell, "Test Libgrave", p);
    const QStringList handBefore = namesIn(p, ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt()) << "the pick is asked, not refused: " << refusalOf(ges).toStdString();
    ASSERT_GT(ask.prompt().options_size(), 1) << "the library's bears and the graveyard's ogre";
    EXPECT_EQ(ask.prompt().responder_player_id(), p->getPlayerId());
    const Event_PromptRequest seen = requestOf(ges, true);
    ASSERT_TRUE(seen.has_prompt());
    EXPECT_EQ(seen.prompt().options_size(), 0) << "the others never see the cards";
    EXPECT_FALSE(seen.prompt().has_total()) << "nor how many cards match (#3131)";
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), 0, done), Response::RespOk)
        << "error: " << refusalOf(done).toStdString();
    EXPECT_EQ(namesIn(p, ZoneNames::HAND).size(), handBefore.size() + 1);
}

TEST_F(ChangezoneFromLibraryDefinedTest, HandAndLibraryPickMovesOneCardToExileAndUndoReturnsIt)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Ogre", ZoneNames::HAND);
    CAST(spell, "Test Handlib", p);
    const int handBefore = zone(p, ZoneNames::HAND)->getCards().size();
    const int exileBefore = zone(p, ZoneNames::EXILE)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt()) << "the pick is asked, not refused: " << refusalOf(ges).toStdString();
    ASSERT_GT(ask.prompt().options_size(), 1) << "the hand's ogre and the library's creatures";
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), 0, done), Response::RespOk)
        << "error: " << refusalOf(done).toStdString();
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), exileBefore + 1);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore - 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), exileBefore);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(ChangezoneFromLibraryDefinedTest, AutomationOffMovesNothing)
{
    startGame(false, false);
    Server_Player *p = players[0];
    CAST(spell, "Test Libgrave", p);
    Server_CardZone *deck = zone(p, ZoneNames::DECK);
    const int libraryBefore = deck->getCards().size();
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(deck->getCards().size(), libraryBefore);
}

} // namespace
