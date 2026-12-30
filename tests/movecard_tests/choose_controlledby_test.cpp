/** @file choose_controlledby_test.cpp
 *  @brief `ChooseCard | ControlledByPlayer$ Chooser/You`: only the chooser's own permanents are offered, the pick is
 *         remembered for the next link, and undo restores it. Left/Right name the chooser's neighbour; other
 *         relative players stay by hand. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"goblin", "Name:Test Goblin\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    {"chooser", "Name:Test Chooser\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ ChooseCard | Cost$ T | Defined$ You | Choices$ Creature | ControlledByPlayer$ Chooser | "
                "Mandatory$ True | SubAbility$ DBDestroy\n"
                "SVar:DBDestroy:DB$ Destroy | Defined$ ChosenCard\n"
                "A:AB$ ChooseCard | Cost$ T | Defined$ You | Choices$ Creature | ControlledByPlayer$ You | "
                "Mandatory$ True | SubAbility$ DBDestroy\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Elf", "Test Bear", "Test Goblin", "Test Chooser"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ControlledByTest : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

class ChooserCardsTest : public ControlledByTest
{
protected:
    Response::ResponseCode run(Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage activated;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, activated), Response::RespOk);
        Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
        Command_ResolveCard resolveCmd;
        resolveCmd.set_card_id(token->getId());
        return players[0]->cmdResolveCard(resolveCmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode pick(const Server_Card *card, GameEventStorage &ges)
    {
        const auto &options = game->getPendingResolve()->spec.options;
        for (int i = 0; i < options.size(); ++i) {
            if (options[i].cardId == card->getId()) {
                Command_PromptResponse cmd;
                cmd.set_prompt_id(pendingId());
                cmd.add_option(unsigned(i));
                ResponseContainer rc(0);
                return players[0]->cmdPromptResponse(cmd, rc, ges);
            }
        }
        ADD_FAILURE() << "no option for " << card->getName().toStdString();
        return Response::RespContextError;
    }

    Response::ResponseCode undoResolve()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }

    void checkOffersOnlyMine(int abilityIndex)
    {
        startGame();
        Server_Card *chooser = put(players[0], QStringLiteral("Test Chooser"));
        Server_Card *elf = put(players[0], QStringLiteral("Test Elf"));
        Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
        Server_Card *theirs = put(players[1], QStringLiteral("Test Goblin"));
        ASSERT_TRUE(chooser && elf && bear && theirs);
        GameEventStorage ges;
        ASSERT_EQ(run(chooser, abilityIndex, ges), Response::RespOk)
            << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
        ASSERT_NE(pendingId(), 0u);
        const auto &options = game->getPendingResolve()->spec.options;
        ASSERT_EQ(options.size(), 2);
        for (const auto &option : options) {
            EXPECT_EQ(option.playerId, players[0]->getPlayerId());
        }
        GameEventStorage done;
        ASSERT_EQ(pick(bear, done), Response::RespOk);
        EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(bear->getId()), nullptr); // destroyed
        EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(theirs->getId()), nullptr);
        EXPECT_EQ(chooser->getChosenCards().size(), 1);

        ASSERT_EQ(undoResolve(), Response::RespOk);
        EXPECT_TRUE(chooser->getChosenCards().isEmpty());
        EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 3);
        EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    }
};

} // namespace

TEST_F(ChooserCardsTest, ChooserOffersOnlyTheChoosersCreaturesAndUndoRestores)
{
    checkOffersOnlyMine(0);
}

TEST_F(ChooserCardsTest, YouOffersOnlyTheCastersCreatures)
{
    checkOffersOnlyMine(1);
}

TEST_F(ChooserCardsTest, SupportCheckAcceptsChooserYouAndNeighbours)
{
    using rules::ScriptAbility;
    const auto reasons = [](const char *who) {
        return rules::checkAbilityLink(ScriptAbility::parse(
            QString("DB$ ChooseCard | Defined$ You | Choices$ Creature | ControlledByPlayer$ %1 | Mandatory$ True")
                .arg(who)));
    };
    EXPECT_TRUE(reasons("Chooser").isEmpty());
    EXPECT_TRUE(reasons("You").isEmpty());
    for (const char *who : {"Remembered", "Opponent"}) {
        EXPECT_FALSE(reasons(who).isEmpty()) << who;
    }
    // Left and Right name the chooser's neighbour (#2578), never the chooser's own cards.
    for (const char *who : {"Left", "Right"}) {
        EXPECT_TRUE(reasons(who).isEmpty()) << who;
        const rules::ChooseCardSpec spec = rules::ChooseCardSpec::parse(ScriptAbility::parse(
            QString("DB$ ChooseCard | Defined$ You | Choices$ Creature | ControlledByPlayer$ %1 | Mandatory$ True")
                .arg(who)));
        EXPECT_EQ(spec.controlledByRelative, QString(who));
        EXPECT_FALSE(spec.chooserCards) << who;
    }
    // a different chooser makes "You" ambiguous
    EXPECT_FALSE(rules::checkAbilityLink(ScriptAbility::parse(
                                             "DB$ ChooseCard | Defined$ Player | Choices$ Creature | "
                                             "ControlledByPlayer$ You"))
                     .isEmpty());
}
