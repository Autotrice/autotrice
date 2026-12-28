/** @file t8_683_attach_and_attached_to_parameters_rest_test.cpp
 *  @brief t8-683 rest: Attach and AttachedTo$ forms, played on a server with the real Forge scripts from
 *         FORGE_CARDSFOLDER (skipped without it). The creatures are made up.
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

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
};

const char *kRealScripts[] = {"a/aura_graft", "p/pacifism", "g/glamer_spinners", "c/curse_of_the_werefox"};

QString forgeFolder()
{
    return QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
}

QString readForge(const QString &path)
{
    QFile file(path);
    EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << path.toStdString();
    return QString::fromUtf8(file.readAll());
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Aura Graft", "Pacifism", "Glamer Spinners", "Curse of the Werefox"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AttachRestTest : public ::testing::Test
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
        const QString folder = forgeFolder();
        if (folder.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
        }
        for (const char *path : kRealScripts) {
            server.library.addScript(path, readForge(folder + '/' + path + ".txt"));
        }
        server.library.addTokenScript("role_monster", readForge(folder + "/../tokenscripts/role_monster.txt"));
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

    /// Moves @p name from the hand to the battlefield with a client command, so its enters trigger is seen.
    static void enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    void attachTo(Server_Card *aura, Server_Card *host)
    {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(aura->getId());
        attach.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(aura->getZone()->getPlayer()->cmdAttachCard(attach, rc, ges), Response::RespOk);
        ASSERT_EQ(aura->getParentCard(), host);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Activates ability @p index of @p card and returns the token it put on the stack.
    Server_Card *activate(Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = players[0]->getZones().value(ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static ServerInfo_Prompt promptOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext).prompt();
            }
        }
        return {};
    }

    static int optionFor(const ServerInfo_Prompt &prompt, const Server_Card *card)
    {
        for (int i = 0; i < prompt.options_size(); ++i) {
            if (prompt.options(i).card_id() == card->getId() &&
                prompt.options(i).player_id() == card->getZone()->getPlayer()->getPlayerId()) {
                return i;
            }
        }
        return -1;
    }
};

void expectSupported(const rules::CardScriptLibrary &library, const char *name)
{
    const auto lookup = library.find(name);
    ASSERT_TRUE(lookup) << name;
    const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << name << ": " << support.vetoReasons.join(", ").toStdString();
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << name << ": " << ability.reasons.join(", ").toStdString();
    }
}

TEST_F(AttachRestTest, AuraGraftIsSupported)
{
    expectSupported(server.library, "Aura Graft");
}

TEST_F(AttachRestTest, AuraGraftTakesTheAuraAndMovesIt)
{
    startGame();
    Server_Card *host = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[1], "Pacifism", ZoneNames::TABLE);
    attachTo(aura, host);
    Server_Card *graft = put(players[0], "Aura Graft", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], graft, aura), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], graft, ges), Response::RespOk);
    const ServerInfo_Prompt ask = promptOf(ges);
    ASSERT_EQ(ask.kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(optionFor(ask, host), -1); // another permanent than the one it is on
    ASSERT_GE(optionFor(ask, theirs), 0);
    const int choice = optionFor(ask, mine);
    ASSERT_GE(choice, 0);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], ask.prompt_id(), {unsigned(choice)}, answered), Response::RespOk);
    EXPECT_EQ(aura->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(aura->getParentCard(), mine);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(aura->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(aura->getParentCard(), host);
}

TEST_F(AttachRestTest, GlamerSpinnersIsSupported)
{
    expectSupported(server.library, "Glamer Spinners");
}

TEST_F(AttachRestTest, GlamerSpinnersMovesEveryAuraToOnePermanentOfTheSameController)
{
    startGame();
    Server_Card *host = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Pacifism", ZoneNames::TABLE);
    Server_Card *second = put(players[1], "Pacifism", ZoneNames::TABLE);
    attachTo(first, host);
    attachTo(second, host);
    enter(players[0], "Glamer Spinners");
    const QList<Server_Card *> stack = players[0]->getZones().value(ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1); // the enters trigger
    ASSERT_EQ(arrow(players[0], stack.first(), host), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], stack.first(), ges), Response::RespOk);
    // `other` is the only other permanent its controller has, so it is taken without asking.
    EXPECT_EQ(first->getParentCard(), other);
    EXPECT_EQ(second->getParentCard(), other);
    EXPECT_NE(mine->getAttachedCards().size(), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(first->getParentCard(), host);
    EXPECT_EQ(second->getParentCard(), host);
}

} // namespace
