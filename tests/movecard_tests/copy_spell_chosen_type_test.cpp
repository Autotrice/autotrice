/** @file copy_spell_chosen_type_test.cpp
 *  @brief ISSUE-1755: a SpellCast trigger with `ValidCard$ Card.ChosenType` copies the spell of the type its source
 * chose (Reflections of Littjara). Made-up cards.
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
    // ISSUE-1755: modelled on Reflections of Littjara: enter, choose a creature type, copy spells of it.
    {"littjara", "Name:Test Littjara\nManaCost:4 U\nTypes:Enchantment\n"
                 "K:ETBReplacement:Other:ChooseCT\n"
                 "SVar:ChooseCT:DB$ ChooseType | Defined$ You | Type$ Creature | "
                 "AILogic$ MostProminentInComputerDeckNonToken\n"
                 "T:Mode$ SpellCast | ValidCard$ Card.ChosenType | ValidActivatingPlayer$ You | "
                 "TriggerZones$ Battlefield | Execute$ TrigCopy\n"
                 "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | AILogic$ Always\n"},
    {"bird", "Name:Test Bird\nManaCost:G\nTypes:Creature Bird\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Littjara", "Test Bird", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopySpellChosenTypeTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from library or hand to @p to outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves the first card called @p name from the library to the hand, then to @p to as a client command so the
    /// server's enter hooks run.
    Server_Card *enter(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        Server_Card *inHand = place(player, name, ZoneNames::HAND);
        if (!inHand) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(player, to)->getCard(inHand->getId());
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(unsigned option)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        GameEventStorage ges;
        return players[0]->cmdPromptResponse(cmd, rc, ges);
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

    static QList<Server_Card *> copiesOn(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }
};

// ISSUE-1755: Reflections of Littjara chose Bird, a Bird creature spell was cast, and no copy was made. The chosen
// type must reach the SpellCast trigger's ValidCard$ Card.ChosenType, and the copy of the permanent spell must enter
// as a token that is a copy of the Bird.
TEST_F(CopySpellChosenTypeTest, ACastSpellOfTheChosenTypeIsCopied)
{
    startGame();
    Server_Card *littjara = enter(players[0], "Test Littjara");
    ASSERT_NE(littjara, nullptr);
    ASSERT_NE(pendingId(), 0u) << "entering asks for a creature type";
    const int birdOption = pendingOptionIndex(game, QStringLiteral("Bird"));
    ASSERT_GE(birdOption, 0);
    ASSERT_EQ(answer(unsigned(birdOption)), Response::RespOk);
    ASSERT_EQ(littjara->getChosenType(), QStringLiteral("Bird"));

    Server_Card *bird = place(players[0], "Test Bird", ZoneNames::HAND);
    ASSERT_NE(bird, nullptr);
    ASSERT_EQ(moveCmd(players[0], {bird}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);

    const QList<Server_Card *> triggered = offers(players[0]);
    ASSERT_EQ(triggered.size(), 1) << "casting a Bird must set off the chosen-type cast trigger";
    ASSERT_EQ(resolveCmd(players[0], triggered.first()), Response::RespOk);

    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    EXPECT_EQ(copies.first()->getName(), QStringLiteral("Test Bird"));

    ASSERT_EQ(resolveCmd(players[0], copies.first()), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    Server_Card *token = nullptr;
    for (Server_Card *card : table->getCards()) {
        if (card != littjara && card != bird) {
            token = card;
        }
    }
    ASSERT_NE(token, nullptr) << "the copy of the permanent spell enters as a token";
    EXPECT_EQ(token->getName(), QStringLiteral("Test Bird"));
    EXPECT_EQ(token->getPT(), QStringLiteral("1/1"));
    EXPECT_EQ(token->getCopyOf(), QStringLiteral("Test Bird"));
}

// The trigger is for the chosen type only: another creature type is not copied.
TEST_F(CopySpellChosenTypeTest, ACastSpellOfAnotherTypeIsNotCopied)
{
    startGame();
    Server_Card *littjara = enter(players[0], "Test Littjara");
    ASSERT_NE(littjara, nullptr);
    ASSERT_NE(pendingId(), 0u);
    const int birdOption = pendingOptionIndex(game, QStringLiteral("Bird"));
    ASSERT_GE(birdOption, 0);
    ASSERT_EQ(answer(unsigned(birdOption)), Response::RespOk);

    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
