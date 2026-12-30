/** @file t8_418_zone_moves_that_enter_attacking_or_under_test.cpp
 *  @brief t8-418: zone moves that enter attacking or under another player's control.
 *  - `DifferentNames$ True` on an untargeted graveyard pick (Eerie Ultimatum): the pick refuses two cards with the
 *    same name, and the support check reads the parameter.
 *  - `GainControl$ True` on a triggered card return from a listed origin (Athreos, Shroud-Veiled): the support check
 *    reads the trigger's taker forms.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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

// The cards are made up. Test Return is Eerie Ultimatum's shape: an untargeted graveyard pick of any number of
// permanents with different names, X being how many different names the graveyard holds.
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"},
    {"return", "Name:Test Return\nManaCost:1 B\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Permanent.YouOwn | "
               "DifferentNames$ True | ChangeNum$ X | Hidden$ True\n"
               "SVar:X:Count$ValidGraveyard Permanent.YouOwn$DifferentCardNames\n"},
    // Shelob, Dread Weaver's shape: a targeted exiled card returns under the caster's control.
    {"reclaim", "Name:Test Reclaim\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ValidTgts$ Creature | "
                "GainControl$ True | Tapped$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Return", "Test Reclaim", "Test Zombie"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 32; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QString notices(const GameEventStorage &ges)
{
    QStringList out;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            out.append(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
        }
    }
    return out.join(QStringLiteral(" | "));
}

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

class T8_418_ZoneMovesTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int count(const Server_Player *player, const char *zone, const QString &name)
    {
        int found = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            found += card->getName() == name ? 1 : 0;
        }
        return found;
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *spell, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, int promptId, const QList<unsigned> &options, GameEventStorage &ges)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(promptId);
        for (unsigned option : options) {
            reply.add_option(option);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(reply, rc, ges);
    }

    static Response::ResponseCode
    arrowToCard(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(arrow, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

TEST_F(T8_418_ZoneMovesTest, DifferentNamesOnAGraveyardPickIsRead)
{
    auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    EXPECT_FALSE(reasons("SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Permanent | "
                         "DifferentNames$ True | ChangeNum$ 2 | Hidden$ True")
                     .contains(QStringLiteral("param:ChangeZone.DifferentNames")));
    // Only True is read; another value stays manual.
    EXPECT_TRUE(reasons("SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Permanent | "
                        "DifferentNames$ Maybe | ChangeNum$ 2 | Hidden$ True")
                    .contains(QStringLiteral("param:ChangeZone.DifferentNames")));
    // A hand pick does not read it.
    EXPECT_TRUE(reasons("SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Permanent | "
                        "DifferentNames$ True | ChangeNum$ 2 | Hidden$ True")
                    .contains(QStringLiteral("param:ChangeZone.DifferentNames")));
}

TEST_F(T8_418_ZoneMovesTest, TriggeredReturnFromAListedOriginReadsGainControl)
{
    auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    // Athreos, Shroud-Veiled: the card the trigger named is in a graveyard or exile.
    EXPECT_FALSE(reasons("DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Battlefield | "
                         "Defined$ TriggeredNewCardLKICopy | GainControl$ True")
                     .contains(QStringLiteral("param:ChangeZone.GainControl")));
    // A taker nobody names stays manual.
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Battlefield | "
                        "Defined$ TriggeredNewCardLKICopy | GainControl$ ChosenPlayer")
                    .contains(QStringLiteral("param:ChangeZone.GainControl")));
    // Shelob, Dread Weaver: a targeted exiled card returns under the caster's control.
    EXPECT_FALSE(reasons("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ValidTgts$ Creature | "
                         "GainControl$ True | Tapped$ True")
                     .contains(QStringLiteral("param:ChangeZone.GainControl")));
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ValidTgts$ Creature | "
                        "GainControl$ ChosenPlayer")
                    .contains(QStringLiteral("param:ChangeZone.GainControl")));
}

TEST_F(T8_418_ZoneMovesTest, TargetedExiledCardComesBackUnderTheCastersControl)
{
    startGame();
    Server_Card *theirs = put(players[1], QStringLiteral("Test Zombie"), ZoneNames::EXILE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Reclaim"), ZoneNames::STACK);
    ASSERT_EQ(arrowToCard(players[0], spell, theirs), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], spell, done), Response::RespOk) << notices(done).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Zombie"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Zombie"), 0);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Zombie"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Zombie"), 1);
}

TEST_F(T8_418_ZoneMovesTest, PickRefusesTwoCardsWithTheSameName)
{
    startGame();
    put(players[0], QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    put(players[0], QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Return"), ZoneNames::STACK);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_EQ(request.prompt().options_size(), 3);
    EXPECT_NE(request.prompt().text().find("(different names)"), std::string::npos);
    // Two cards of one name: the pick is refused and nothing moves.
    QList<unsigned> same;
    for (int i = 0; i < request.prompt().options_size() && same.isEmpty(); ++i) {
        for (int j = i + 1; j < request.prompt().options_size(); ++j) {
            if (request.prompt().options(i).label() == request.prompt().options(j).label()) {
                same = {unsigned(i), unsigned(j)};
                break;
            }
        }
    }
    ASSERT_EQ(same.size(), 2);
    GameEventStorage refused;
    EXPECT_NE(answer(players[0], request.prompt().prompt_id(), same, refused), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Zombie"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Zombie"), 2);
}

TEST_F(T8_418_ZoneMovesTest, PickTakesDifferentNamesAndUndoPutsThemBack)
{
    startGame();
    put(players[0], QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    put(players[0], QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Return"), ZoneNames::STACK);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_EQ(request.prompt().options_size(), 3);
    QList<unsigned> different;
    QString firstName;
    for (int i = 0; i < request.prompt().options_size(); ++i) {
        const QString name = QString::fromStdString(request.prompt().options(i).label());
        if (different.isEmpty()) {
            firstName = name;
            different.append(unsigned(i));
        } else if (name != firstName) {
            different.append(unsigned(i));
            break;
        }
    }
    ASSERT_EQ(different.size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), different, done), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Zombie") + count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Zombie"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Zombie"), 2);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}
