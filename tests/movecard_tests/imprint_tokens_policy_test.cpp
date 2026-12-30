/** @file imprint_tokens_policy_test.cpp
 *  @brief `ImprintTokens$ True` on a Token link and on a CopyPermanent link follow one policy: the made tokens join
 *         the source's imprinted set (Forge's TokenEffectBase calls `host.addImprintedCard`, and a script clears the
 *         set itself with `Cleanup | ClearImprinted$`). A second resolve keeps the earlier resolve's tokens imprinted,
 *         and undoing it puts the set back as it was. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Whenever another creature of ours dies, make a token imprinted on this permanent (a Token link).
    {"token imprinter",
     "Name:Test Token Imprinter\nManaCost:3 G\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.Other+YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigToken\n"
     "SVar:TrigToken:DB$ Token | TokenScript$ tok_goblin | ImprintTokens$ True\n"},
    // The same with a copy of the creature that died (a CopyPermanent link).
    {"copy imprinter",
     "Name:Test Copy Imprinter\nManaCost:3 G\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.Other+YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigCopy\n"
     "SVar:TrigCopy:DB$ CopyPermanent | Defined$ TriggeredCardLKICopy | ImprintTokens$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Token Imprinter", "main");
    deck.addCard("Test Copy Imprinter", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ImprintTokensPolicyTest : public ::testing::Test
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
        server.library.addTokenScript("tok_goblin", "Name:Goblin\nManaCost:no cost\nTypes:Creature Goblin\nPT:1/1\n");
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
                          .startingLifeTotal = 20,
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

    /// A card from the library or hand to @p to, outside any command (so nothing triggers off it).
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    /// Kills a bear of ours and resolves the one trigger it offers; returns the token the resolve made.
    Server_Card *killBearAndResolve(Server_Card *imprinter)
    {
        Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
        if (!bear) {
            return nullptr;
        }
        const QList<Server_Card *> before = zone(players[0], ZoneNames::TABLE)->getCards();
        EXPECT_EQ(moveCmd(players[0], bear, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
        const QList<Server_Card *> offered = offers(players[0]);
        EXPECT_EQ(offered.size(), 1) << "the imprinter's trigger is offered";
        if (offered.size() != 1) {
            return nullptr;
        }
        EXPECT_EQ(offered[0]->getOfferedTriggerSource(), imprinter);
        EXPECT_EQ(resolveCmd(players[0], offered[0]), Response::RespOk);
        EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing is left open";
        Server_Card *made = nullptr;
        for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
            if (!before.contains(card)) {
                EXPECT_EQ(made, nullptr) << "one token per resolve";
                made = card;
            }
        }
        EXPECT_NE(made, nullptr) << "the resolve made a token";
        return made;
    }

    void undoOne()
    {
        Command_UndoResolve undo;
        GameEventStorage ges;
        ResponseContainer rc2(0);
        EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// Two resolves of @p imprinterName's trigger: each one's token joins the imprinted set. Undoing the second
    /// resolve leaves only the first one's token; undoing the first as well leaves the set empty.
    void expectTwoResolvesAccumulate(const QString &imprinterName)
    {
        startGame();
        Server_Card *imprinter = put(players[0], imprinterName);
        ASSERT_NE(imprinter, nullptr);
        Server_Card *first = killBearAndResolve(imprinter);
        ASSERT_NE(first, nullptr);
        EXPECT_EQ(imprinter->getImprintedCards(), QList<Server_Card *>{first});
        Server_Card *second = killBearAndResolve(imprinter);
        ASSERT_NE(second, nullptr);
        EXPECT_EQ(imprinter->getImprintedCards(), (QList<Server_Card *>{first, second}))
            << "the second resolve's token joins the set; the first one's stays imprinted";
        undoOne();
        EXPECT_EQ(imprinter->getImprintedCards(), QList<Server_Card *>{first}) << "undo takes only its token off";
        // The history is [move bear, resolve 1, move bear, resolve 2]: each manual move is its own (Snapshot) entry,
        // so the first resolve is the third undo from here.
        ASSERT_EQ(game->resolveRecordCount(), 3);
        ASSERT_EQ(game->resolveRecordAt(2).kind, ResolveRecord::Snapshot);
        undoOne();
        EXPECT_EQ(imprinter->getImprintedCards(), QList<Server_Card *>{first}) << "undoing the move leaves the set";
        ASSERT_EQ(game->resolveRecordCount(), 2);
        ASSERT_NE(game->resolveRecordAt(1).kind, ResolveRecord::Snapshot) << "the first resolve is next";
        undoOne();
        EXPECT_TRUE(imprinter->getImprintedCards().isEmpty())
            << "undoing the first resolve too puts the empty set back";
        EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(first)) << "and takes its token away";
    }
};

} // namespace

TEST_F(ImprintTokensPolicyTest, TokenLinkAddsToTheImprintedSet)
{
    expectTwoResolvesAccumulate(QStringLiteral("Test Token Imprinter"));
}

TEST_F(ImprintTokensPolicyTest, CopyPermanentLinkAddsToTheImprintedSet)
{
    expectTwoResolvesAccumulate(QStringLiteral("Test Copy Imprinter"));
}
