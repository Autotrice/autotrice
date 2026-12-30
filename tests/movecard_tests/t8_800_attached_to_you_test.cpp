/** @file t8_800_attached_to_you_test.cpp
 *  @brief ChangeZone AttachedToPlayer$ You: remembered Curses return from a graveyard attached to the caster.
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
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
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
    {"curse", "Name:Test Curse\nManaCost:B\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"},
    {"plain", "Name:Test Plain Aura\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    // Put a card from the hand into the graveyard, then return what that moved attached to you (Lynde's shape).
    {"cycle", "Name:Test Cycle\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Graveyard | ChangeType$ Aura | "
              "RememberChanged$ True | SubAbility$ DBBack\n"
              "SVar:DBBack:DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Battlefield | "
              "AttachedToPlayer$ You\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Curse", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Plain Aura", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Cycle", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// Whether the one ability of a made-up face is automated by the support check.
bool supportedLine(const QString &line)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nA:") + line + QLatin1Char('\n');
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return false;
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    return support.abilities.size() == 1 && support.abilities[0].supported;
}

class T8800AttachedToYouTest : public ::testing::Test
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

    static Server_Card *findIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static int counterTotal(const Server_Card *card)
    {
        int total = 0;
        for (int amount : card->getCounters()) {
            total += amount;
        }
        return total;
    }

    /// Casts @p spell (no target) and answers its card pick, if one is asked, with @p choice.
    Response::ResponseCode castPicking(Server_Player *caster, const QString &spell, const Server_Card *choice)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        Command_ResolveCard cmd;
        cmd.set_card_id(onStack->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = caster->cmdResolveCard(cmd, rc, ges);
        const PendingResolve *pending = game->getPendingResolve();
        if (code != Response::RespOk || !pending) {
            return code;
        }
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].cardId == choice->getId()) {
                Command_PromptResponse answer;
                answer.set_prompt_id(pending->promptId);
                answer.add_option(unsigned(i));
                ResponseContainer answerRc(0);
                GameEventStorage answered;
                return caster->cmdPromptResponse(answer, answerRc, answered);
            }
        }
        ADD_FAILURE() << "no option for " << choice->getName().toStdString();
        return Response::RespContextError;
    }

    Response::ResponseCode attachTo(Server_Card *aura, Server_Card *host)
    {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(aura->getId());
        attach.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return aura->getZone()->getPlayer()->cmdAttachCard(attach, rc, ges);
    }

    /// Casts the cycle spell and answers its pick of @p choice from the hand.
    Response::ResponseCode cycle(Server_Player *caster, const Server_Card *choice)
    {
        return castPicking(caster, QStringLiteral("Test Cycle"), choice);
    }
};

TEST_F(T8800AttachedToYouTest, ACurseReturnsAttachedToTheCasterAndUndoDetachesIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *curse = put(p, QStringLiteral("Test Curse"), ZoneNames::HAND);
    ASSERT_NE(curse, nullptr);
    ASSERT_EQ(cycle(p, curse), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_NE(curse->getZone(), nullptr);
    EXPECT_EQ(curse->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(curse->getEnchantedPlayerId(), p->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    Command_UndoResolve undo;
    ASSERT_EQ(p->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    ASSERT_NE(curse->getZone(), nullptr);
    EXPECT_EQ(curse->getZone()->getName(), QString(ZoneNames::HAND));
}

TEST_F(T8800AttachedToYouTest, AnAuraThatCannotEnchantAPlayerIsNotReturnedAttached)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *aura = put(p, QStringLiteral("Test Plain Aura"), ZoneNames::HAND);
    ASSERT_NE(aura, nullptr);
    cycle(p, aura);
    ASSERT_NE(aura->getZone(), nullptr);
    EXPECT_NE(aura->getZone()->getName(), QString(ZoneNames::TABLE)) << "left for the player to resolve by hand";
}

} // namespace
