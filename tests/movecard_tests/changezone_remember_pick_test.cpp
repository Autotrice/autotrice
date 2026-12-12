/** @file changezone_remember_pick_test.cpp
 *  @brief `RememberChanged$` on a ChangeZone pick from another player's hand into exile: a later link of the resolve
 *  reads the remembered card.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"test bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"test zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"},
    {"test seize",
     "Name:Test Seize\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Hand | Destination$ Exile | DefinedPlayer$ Targeted | "
     "Chooser$ You | ChangeType$ Zombie | ChangeNum$ 1 | Mandatory$ True | RememberChanged$ True | "
     "SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    {"test snatch", "Name:Test Snatch\nManaCost:1 B\nTypes:Sorcery\n"
                    "A:SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Hand | Destination$ Exile | Chooser$ You | "
                    "ChangeType$ Zombie | ChangeNum$ 1 | Mandatory$ True | RememberChanged$ True | SubAbility$ DBGain\n"
                    "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Seize", "Test Snatch", "Test Zombie"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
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

class ChangeZoneRememberPickTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    arrowToPlayer(Server_Player *player, const Server_Card *spell, const Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p name at the second player, picks one of their zombies, checks the later link counted it, and undoes.
    void pickRememberedAndUndo(const QString &name)
    {
        startGame();
        Server_Player *caster = players[0];
        Server_Player *target = players[1];
        put(target, QStringLiteral("Test Zombie"), ZoneNames::HAND);
        put(target, QStringLiteral("Test Zombie"), ZoneNames::HAND);
        Server_CardZone *hand = target->getZones().value(ZoneNames::HAND);
        Server_CardZone *exile = target->getZones().value(ZoneNames::EXILE);
        const auto before = hand->getCards().size();
        const int life = caster->getCounters().value(0)->getCount();
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        ASSERT_EQ(arrowToPlayer(caster, spell, target), Response::RespOk);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage asked;
        ASSERT_EQ(caster->cmdResolveCard(cmd, rc, asked), Response::RespOk);
        const Event_PromptRequest request = requestOf(asked);
        ASSERT_GE(request.prompt().options_size(), 2);
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(0);
        GameEventStorage done;
        ASSERT_EQ(caster->cmdPromptResponse(reply, rc, done), Response::RespOk);
        EXPECT_EQ(hand->getCards().size(), before - 1);
        EXPECT_EQ(exile->getCards().size(), 1);
        EXPECT_EQ(caster->getCounters().value(0)->getCount(), life + 1);

        ASSERT_EQ(undoResolve(caster), Response::RespOk);
        EXPECT_EQ(hand->getCards().size(), before);
        EXPECT_EQ(exile->getCards().size(), 0);
        EXPECT_EQ(caster->getCounters().value(0)->getCount(), life);
    }
};

} // namespace

TEST_F(ChangeZoneRememberPickTest, SupportCheck)
{
    for (const char *name : {"Test Seize", "Test Snatch"}) {
        const auto lookup = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(lookup);
        for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
            EXPECT_TRUE(ability.supported) << ability.reasons.join(',').toStdString();
        }
    }
    auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    const QString refused = QStringLiteral("param:ChangeZone.DefinedPlayer");
    EXPECT_FALSE(reasons("DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | ChangeType$ Card | "
                         "DefinedPlayer$ Player | RememberChanged$ True")
                     .contains(refused));
    // A hidden destination, an imprint, and forgetting between several target players stay manual.
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Hand | Destination$ Library | DefinedPlayer$ Player | "
                        "RememberChanged$ True")
                    .contains(refused));
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | DefinedPlayer$ Opponent | Imprint$ True")
                    .contains(refused));
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ValidTgts$ Player | "
                        "RememberChanged$ True | ForgetOtherRemembered$ True")
                    .contains(refused));
}

TEST_F(ChangeZoneRememberPickTest, DefinedPlayerPickIsRemembered)
{
    pickRememberedAndUndo(QStringLiteral("Test Seize"));
}

TEST_F(ChangeZoneRememberPickTest, TargetPlayerPickIsRemembered)
{
    pickRememberedAndUndo(QStringLiteral("Test Snatch"));
}
