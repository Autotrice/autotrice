/** @file t8_816_chosen_card_gated_library_move_test.cpp
 *  @brief T8-816: a link gated on the ChosenCard after an optional Library->Battlefield move (Planar Genesis shape).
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
#include <QStringList>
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

// Planar Genesis' chain, with made-up names.
const char *kGenesis =
    "Name:Test Genesis\n"
    "ManaCost:G U\n"
    "Types:Instant\n"
    "A:SP$ PeekAndReveal | Defined$ You | PeekAmount$ 4 | NoReveal$ True | RememberPeeked$ True | SubAbility$ PickOne "
    "| StackDescription$ SpellDescription | SpellDescription$ x\n"
    "SVar:PickOne:DB$ ChooseCard | Defined$ You | Amount$ 1 | ChoiceTitle$ Choose | Choices$ Card.IsRemembered | "
    "Mandatory$ True | ChoiceZone$ Library | SubAbility$ DBChangeZoneBattlefield\n"
    "SVar:DBChangeZoneBattlefield:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | Defined$ ChosenCard | "
    "ConditionDefined$ Remembered | ConditionPresent$ Card.Land+ChosenCard | ConditionCompare$ EQ1 | Tapped$ True | "
    "Optional$ True | SubAbility$ DBChangeZoneHand | StackDescription$ None\n"
    "SVar:DBChangeZoneHand:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Library | Destination$ Hand | "
    "ConditionDefined$ Remembered | ConditionPresent$ Card.ChosenCard+inZoneBattlefield | ConditionCompare$ EQ0 | "
    "SubAbility$ DBRestRandomOrder | StackDescription$ None\n"
    "SVar:DBRestRandomOrder:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Library | Destination$ "
    "Library | LibraryPosition$ -1 | RandomOrder$ True | SubAbility$ DBCleanup | StackDescription$ None\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True | ClearRemembered$ True\n";

QStringList reasonsOf(const char *script)
{
    QStringList all;
    for (const rules::CardFace &face : rules::CardScript::parse(QString::fromUtf8(script)).faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            all += ability.reasons;
        }
    }
    all.removeDuplicates();
    return all;
}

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"genesis", kGenesis},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Genesis", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChosenCardGatedMoveTest : public ::testing::Test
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

    /// Moves the first card called @p name (hand first, then library) to @p to at position @p x.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to, int x = 0)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    Server_Card *card = cards[i];
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : card->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), x, 0),
                              Response::RespOk);
                    return zone(player, to)->getCards().isEmpty() ? nullptr : zone(player, to)->getCards().value(x);
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Stacks the library: @p names from the top down.
    static void stackTop(Server_Player *player, const QStringList &names)
    {
        for (int i = names.size() - 1; i >= 0; --i) {
            put(player, names[i], ZoneNames::DECK, 0);
        }
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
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

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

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
    return out;
}

Response::ResponseCode answer(Server_Player *player, const Event_PromptRequest &ask, int option, GameEventStorage &ges)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(ask.prompt().prompt_id());
    if (option >= 0) {
        cmd.add_option(option);
    }
    ResponseContainer rc(0);
    return player->cmdPromptResponse(cmd, rc, ges);
}

/// Casts Test Genesis over a library whose top is @p top, looks, picks card @p pick. Returns the optional move's
/// question (empty when none was asked) and leaves its storage in @p after.
struct Run
{
    Event_PromptRequest ask;
    GameEventStorage after;
    Response::ResponseCode code = Response::RespOk;
};

} // namespace

TEST(ChosenCardGatedMoveSupport, GenesisShapeIsSupported)
{
    EXPECT_TRUE(reasonsOf(kGenesis).isEmpty()) << reasonsOf(kGenesis).join(",").toStdString();
}

namespace
{
std::string variantReasons(const char *from, const char *to)
{
    QString script = QString::fromUtf8(kGenesis);
    EXPECT_TRUE(script.contains(QLatin1String(from)));
    script.replace(QLatin1String(from), QLatin1String(to));
    return reasonsOf(script.toUtf8().constData()).join(",").toStdString();
}
} // namespace

TEST(ChosenCardGatedMoveSupport, AGuardedMoveStaysManual)
{
    // Whiskervale Forerunner's move is also gated on the turn: the server cannot judge that at plan time.
    EXPECT_FALSE(variantReasons("Defined$ ChosenCard | ConditionDefined$ Remembered | ConditionPresent$ Card.Land",
                                "Defined$ ChosenCard | ConditionPlayerTurn$ True | ConditionDefined$ Remembered | "
                                "ConditionPresent$ Card.Land")
                     .empty());
}

TEST(ChosenCardGatedMoveSupport, AGateBeyondTheZoneStaysManual)
{
    // Break Out's hand gate also names a card type: not only the chosen card's zone.
    EXPECT_FALSE(
        variantReasons("Card.ChosenCard+inZoneBattlefield", "Card.Creature+ChosenCard+inZoneBattlefield").empty());
    EXPECT_FALSE(variantReasons("ConditionDefined$ Remembered | ConditionPresent$ Card.ChosenCard+inZoneBattlefield",
                                "ConditionPlayerTurn$ True | ConditionDefined$ Remembered | "
                                "ConditionPresent$ Card.ChosenCard+inZoneBattlefield")
                     .empty());
}

#define SETUP_GENESIS(top)                                                                                             \
    startGame();                                                                                                       \
    Server_Player *p = players[0];                                                                                     \
    stackTop(p, top);                                                                                                  \
    Server_Card *spell = put(p, "Test Genesis", ZoneNames::STACK);                                                     \
    ASSERT_NE(spell, nullptr);                                                                                         \
    const QStringList handBefore = namesIn(p, ZoneNames::HAND);                                                        \
    const int libraryBefore = zone(p, ZoneNames::DECK)->getCards().size();                                             \
    const int tableBefore = zone(p, ZoneNames::TABLE)->getCards().size();                                              \
    GameEventStorage ges;                                                                                              \
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();                               \
    const Event_PromptRequest peek = requestOf(ges);                                                                   \
    ASSERT_TRUE(peek.has_prompt());                                                                                    \
    GameEventStorage looked;                                                                                           \
    ASSERT_EQ(answer(p, peek, -1, looked), Response::RespOk);                                                          \
    const Event_PromptRequest pick = requestOf(looked);                                                                \
    ASSERT_TRUE(pick.has_prompt())

TEST_F(ChosenCardGatedMoveTest, AChosenLandMayEnterTappedAndNothingGoesToHand)
{
    SETUP_GENESIS((QStringList{"Forest", "Test Bear", "Test Bear", "Test Bear"}));
    GameEventStorage chosen;
    ASSERT_EQ(answer(p, pick, 0, chosen), Response::RespOk) << refusalOf(chosen).toStdString();
    const Event_PromptRequest may = requestOf(chosen);
    ASSERT_TRUE(may.has_prompt()) << "the land may be put onto the battlefield: asked";
    GameEventStorage done;
    ASSERT_EQ(answer(p, may, 0, done), Response::RespOk) << refusalOf(done).toStdString();
    ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), tableBefore + 1)
        << "hand " << namesIn(p, ZoneNames::HAND).join(",").toStdString() << " lib "
        << zone(p, ZoneNames::DECK)->getCards().size() << " libbefore " << libraryBefore << " refusal "
        << refusalOf(done).toStdString() << " more prompt " << requestOf(done).has_prompt();
    const Server_Card *land = zone(p, ZoneNames::TABLE)->getCards().last();
    EXPECT_EQ(land->getName(), QString("Forest"));
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(namesIn(p, ZoneNames::HAND), handBefore) << "the chosen card is on the battlefield, not in hand";
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), libraryBefore - 1);
    // undo puts the land back on top and the library as it was
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), tableBefore);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), libraryBefore);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().first()->getName(), QString("Forest"));
    EXPECT_EQ(namesIn(p, ZoneNames::HAND), handBefore);
}

TEST_F(ChosenCardGatedMoveTest, DecliningTheLandMoveTakesItToHand)
{
    SETUP_GENESIS((QStringList{"Forest", "Test Bear", "Test Bear", "Test Bear"}));
    GameEventStorage chosen;
    ASSERT_EQ(answer(p, pick, 0, chosen), Response::RespOk) << refusalOf(chosen).toStdString();
    const Event_PromptRequest may = requestOf(chosen);
    ASSERT_TRUE(may.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(p, may, 1, done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), tableBefore);
    EXPECT_EQ(namesIn(p, ZoneNames::HAND).size(), handBefore.size() + 1);
    EXPECT_EQ(namesIn(p, ZoneNames::HAND).last(), QString("Forest"));
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_EQ(namesIn(p, ZoneNames::HAND), handBefore);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), libraryBefore);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().first()->getName(), QString("Forest"));
}

TEST_F(ChosenCardGatedMoveTest, ANonLandGoesToHandWithoutTheQuestion)
{
    SETUP_GENESIS((QStringList{"Forest", "Test Bear", "Test Bear", "Test Bear"}));
    GameEventStorage done;
    ASSERT_EQ(answer(p, pick, 1, done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_FALSE(requestOf(done).has_prompt()) << "a nonland is never offered the battlefield";
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), tableBefore);
    EXPECT_EQ(namesIn(p, ZoneNames::HAND).size(), handBefore.size() + 1);
    EXPECT_EQ(namesIn(p, ZoneNames::HAND).last(), QString("Test Bear"));
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_EQ(namesIn(p, ZoneNames::HAND), handBefore);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), libraryBefore);
}
