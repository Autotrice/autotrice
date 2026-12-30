/** @file t8_917_effect_imprint_on_host_test.cpp
 *  @brief t8-917: an Effect with `ImprintOnHost$ True` (a play-until-you-exile-another permission) and the
 *         `ChangeZone | Defined$ Imprinted | Origin$ Command | Destination$ Exile` that ends the previous one.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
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
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    {"foes", "Name:Test Foes\nManaCost:1 G\nTypes:Creature Rogue\nPT:2/2\n"
             "A:AB$ ChangeZone | Cost$ 0 | Defined$ Imprinted | Origin$ Command | Destination$ Exile | "
             "SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True | SubAbility$ DBExile\n"
             "SVar:DBExile:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
             "RememberChanged$ True | SubAbility$ DBEffect\n"
             "SVar:DBEffect:DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Play | Duration$ Permanent | "
             "ForgetOnMoved$ Exile | ImprintOnHost$ True\n"
             "SVar:Play:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"
             "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | "
             "Execute$ DBCleanup2\n"
             "SVar:DBCleanup2:DB$ Cleanup | ClearImprinted$ True\n"},
    {"amulet", "Name:Test Amulet\nManaCost:1 G\nTypes:Artifact\n"
               "A:AB$ ChangeZone | Cost$ 0 | Defined$ Imprinted | Origin$ Command | Destination$ Exile | "
               "SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True | SubAbility$ DBExile\n"
               "SVar:DBExile:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
               "RememberChanged$ True | SubAbility$ DBEffect\n"
               "SVar:DBEffect:DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Play | Duration$ Permanent | "
               "ForgetOnMoved$ Exile | ImprintOnHost$ True\n"
               "SVar:Play:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"
               "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | "
               "Execute$ DBCleanup2\n"
               "SVar:DBCleanup2:DB$ Cleanup | ClearImprinted$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Foes", "main");
    deck.addCard("Test Amulet", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8917Test : public ::testing::Test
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

bool supported(const char *text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(text)).faces[0]);
    for (const auto &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return !s.abilities.isEmpty();
}

const char *kFoes = "Name:Test Foes\nManaCost:1 G\nTypes:Creature Rogue\nPT:2/2\n"
                    "A:AB$ ChangeZone | Cost$ 0 | Defined$ Imprinted | Origin$ Command | Destination$ Exile | "
                    "SubAbility$ DBCleanup\n"
                    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True | SubAbility$ DBExile\n"
                    "SVar:DBExile:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
                    "RememberChanged$ True | SubAbility$ DBEffect\n"
                    "SVar:DBEffect:DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Play | "
                    "Duration$ Permanent | ForgetOnMoved$ Exile | ImprintOnHost$ True\n"
                    "SVar:Play:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile\n";

TEST(T8917Support, ImprintOnHostEffectChainIsSupported)
{
    EXPECT_TRUE(supported(kFoes));
}

TEST(T8917Support, OtherCommandZoneMovesStayRefused)
{
    EXPECT_FALSE(
        supported("Name:T\nManaCost:1 G\nTypes:Creature Rogue\nPT:2/2\n"
                  "A:AB$ ChangeZone | Cost$ 0 | Defined$ Remembered | Origin$ Command | Destination$ Exile\n"));
    EXPECT_FALSE(supported("Name:T\nManaCost:1 G\nTypes:Creature Rogue\nPT:2/2\n"
                           "A:AB$ ChangeZone | Cost$ 0 | Defined$ Imprinted | Origin$ Command | Destination$ Exile | "
                           "Imprint$ True\n"));
}

// The three printed shapes: a triggered host (Furious Rise, Superior Foes) with the host's own cleanup trigger.
TEST(T8917Support, HostTriggerWithItsOwnCleanupIsSupported)
{
    EXPECT_TRUE(supported(
        "Name:Rise\nManaCost:2 R\nTypes:Enchantment\n"
        "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ ExileSelf\n"
        "SVar:ExileSelf:DB$ ChangeZone | Defined$ Imprinted | Origin$ Command | Destination$ Exile | "
        "SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True | SubAbility$ DBExile\n"
        "SVar:DBExile:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
        "RememberChanged$ True | SubAbility$ DBEffect | AILogic$ ExileAndPlayUntilEOT\n"
        "SVar:DBEffect:DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Play | Duration$ Permanent | "
        "ForgetOnMoved$ Exile | ImprintOnHost$ True\n"
        "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ DBCleanup2\n"
        "SVar:DBCleanup2:DB$ Cleanup | ClearImprinted$ True\n"
        "SVar:Play:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"));
}

TEST(T8917Support, ImprintOnHostOtherThanTrueStaysRefused)
{
    std::string text = kFoes;
    text.replace(text.find("ImprintOnHost$ True"), 19, "ImprintOnHost$ False");
    EXPECT_FALSE(supported(text.c_str()));
}

TEST(T8917Support, CommandOriginToAnotherDestinationStaysRefused)
{
    std::string text = kFoes;
    text.replace(text.find("Destination$ Exile"), 18, "Destination$ Hand");
    EXPECT_FALSE(supported(text.c_str()));
}

class T8917Run : public T8917Test
{
protected:
    Server_Card *foes = nullptr;

    void begin()
    {
        startGame();
        foes = put(players[0], QStringLiteral("Test Foes"));
        ASSERT_NE(foes, nullptr);
    }

    void activateAndResolve()
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(foes->getId());
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        ASSERT_FALSE(stack.isEmpty());
        GameEventStorage res;
        ASSERT_EQ(resolve(players[0], stack.last(), res), Response::RespOk);
    }

    bool mayPlay(const Server_Card *card) const
    {
        for (const auto &g : game->getPlayBook().all()) {
            if (g.cardId == card->getId() && g.zone == QLatin1String(ZoneNames::EXILE)) {
                return true;
            }
        }
        return false;
    }

    /// The exiled card that is not @p other (the zone holds at most the two the test made).
    Server_Card *exiledOtherThan(const Server_Card *other)
    {
        for (Server_Card *card : zone(players[0], ZoneNames::EXILE)->getCards()) {
            if (card != other) {
                return card;
            }
        }
        return nullptr;
    }
};

TEST_F(T8917Run, NextActivationEndsThePreviousPermissionAndUndoRestoresIt)
{
    begin();
    activateAndResolve();
    Server_Card *a = exiledOtherThan(nullptr);
    ASSERT_NE(a, nullptr);
    EXPECT_TRUE(mayPlay(a));
    activateAndResolve();
    Server_Card *b = exiledOtherThan(a);
    ASSERT_NE(b, nullptr);
    EXPECT_FALSE(mayPlay(a));
    EXPECT_TRUE(mayPlay(b));
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(mayPlay(a));
    EXPECT_FALSE(mayPlay(b));
    GameEventStorage undoFirst;
    ASSERT_EQ(undoResolve(players[0], undoFirst), Response::RespOk);
    EXPECT_FALSE(mayPlay(a));
}

TEST_F(T8917Run, PermissionOnTheLatestCardStaysWhenTheHostLeaves)
{
    begin();
    activateAndResolve();
    Server_Card *a = exiledOtherThan(nullptr);
    ASSERT_NE(a, nullptr);
    CardToMove move;
    move.set_card_id(foes->getId());
    GameEventStorage mv;
    ASSERT_EQ(
        players[0]->moveCard(mv, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0),
        Response::RespOk);
    EXPECT_TRUE(mayPlay(a));
}

TEST_F(T8917Run, HostLeavingPutsNoCleanupTriggerOnTheStack)
{
    begin();
    foes = put(players[0], QStringLiteral("Test Amulet"));
    ASSERT_NE(foes, nullptr);
    activateAndResolve();
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(players[0]->getPlayerId());
    move->set_start_zone(ZoneNames::TABLE);
    move->mutable_cards_to_move()->add_card()->set_card_id(foes->getId());
    move->set_target_player_id(players[0]->getPlayerId());
    move->set_target_zone(ZoneNames::GRAVE);
    move->set_x(0);
    move->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    // The script's own ChangesZone trigger is only `Cleanup | ClearImprinted` (no `Static$ True`): bookkeeping, not
    // a stack object.
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(T8917Run, TokenHostGoneBeforeResolutionStillGrantsThePermission)
{
    begin();
    {
        Command_CreateToken token;
        token.set_zone(ZoneNames::TABLE);
        token.set_card_name("Test Foes");
        token.set_pt("2/2");
        token.set_destroy_on_zone_change(true);
        ResponseContainer trc(0);
        GameEventStorage setup;
        ASSERT_EQ(players[0]->cmdCreateToken(token, trc, setup), Response::RespOk);
        foes = nullptr;
        for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
            foes = c->getName() == "Test Foes" && c->getDestroyOnZoneChange() ? c : foes;
        }
        ASSERT_NE(foes, nullptr);
    }
    Command_ActivateAbility cmd;
    cmd.set_card_id(foes->getId());
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    Server_Card *ability = stack.last();
    // The host leaves while its ability is on the stack (a token copy ceases to exist).
    CardToMove move;
    move.set_card_id(foes->getId());
    GameEventStorage mv;
    ASSERT_EQ(
        players[0]->moveCard(mv, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0),
        Response::RespOk);
    GameEventStorage res;
    const Response::ResponseCode code = resolve(players[0], ability, res);
    ASSERT_EQ(code, Response::RespOk);
    Server_Card *a = exiledOtherThan(nullptr);
    ASSERT_NE(a, nullptr);
    EXPECT_TRUE(mayPlay(a));
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_FALSE(mayPlay(a));
}

} // namespace
