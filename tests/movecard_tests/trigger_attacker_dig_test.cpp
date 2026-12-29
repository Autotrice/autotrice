/** @file trigger_attacker_dig_test.cpp
 *  @brief TriggerObjectsAttackers$Amount: a Dig whose size is an AttackersDeclared trigger's matched attackers,
 *         followed by a Dig of what is left. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"seeker",
     "Name:Test Seeker\nManaCost:G\nTypes:Creature Advisor\nPT:1/1\n"
     "T:Mode$ AttackersDeclared | ValidAttackers$ Bird.YouCtrl | Execute$ TrigDig | TriggerZones$ "
     "Battlefield\n"
     "SVar:TrigDig:DB$ Dig | DigNum$ X | ChangeNum$ 1 | Optional$ True | ChangeValid$ Card | DestinationZone$ "
     "Hand | DestinationZone2$ Library | LibraryPosition2$ 0 | SkipReorder$ True | RememberChanged$ True | "
     "SubAbility$ DBDig\n"
     "SVar:DBDig:DB$ Dig | DigNum$ Y | ChangeNum$ Any | ChangeValid$ Land | Tapped$ True | DestinationZone$ "
     "Battlefield | DestinationZone2$ Graveyard | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:TriggerObjectsAttackers$Amount\nSVar:Y:SVar$X/Minus.Z\nSVar:Z:Remembered$Amount\n"},
    {"finch", "Name:Test Finch\nManaCost:W\nTypes:Creature Bird\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nManaCost:no cost\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Seeker", "Test Finch", "Test Finch", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AttackerCountDigTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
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
                move.set_card_id(index); // hidden zones address a card by position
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

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to, int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        if (faceDown >= 0) {
            item->set_face_down(faceDown != 0);
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name, int faceDown = -1)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK, faceDown) : Response::RespNameNotFound;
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

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }

    static constexpr int kDeclareAttackers = 5;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Puts @p name on player 0's battlefield and declares it against @p defender.
    Server_Card *attacker(const QString &name, int defender = 1, int defenderCard = -1)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        EXPECT_EQ(declare(players[0], card, defender, defenderCard), Response::RespOk);
        return card;
    }

    Server_Card *resolveOffer(GameEventStorage &ges)
    {
        Server_Card *offer = offers(players[0]).value(0);
        EXPECT_NE(offer, nullptr);
        if (offer) {
            Command_ResolveCard cmd;
            cmd.set_card_id(offer->getId());
            EXPECT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        }
        return offer;
    }

    void answer(std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(game->getPendingResolve()->promptId);
        for (unsigned option : options) {
            cmd.add_option(option);
        }
        ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    static QList<int> ids(const char *name, Server_Player *player)
    {
        QList<int> result;
        for (const Server_Card *card : zone(player, name)->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    /// Two Birds and a Bear attack; the Bear is not counted.
    void attackWithTwoBirds()
    {
        startGame();
        place(players[0], "Test Seeker", ZoneNames::TABLE);
        game->setActivePhase(kDeclareAttackers);
        attacker("Test Finch");
        attacker("Test Finch");
        attacker("Test Bear");
        ASSERT_EQ(confirm(players[0]), Response::RespOk);
        ASSERT_EQ(offers(players[0]).size(), 1);
        ASSERT_EQ(offers(players[0]).first()->getOfferedEvent().amount, 2);
    }
};

} // namespace

TEST_F(AttackerCountDigTest, LooksAtThatManyThenPutsTheRemainingLandsOntoTheBattlefield)
{
    attackWithTwoBirds();
    const QList<int> before = ids(ZoneNames::DECK, players[0]);
    GameEventStorage first;
    resolveOffer(first);
    GameEventStorage second;
    answer({0}, second); // the top card to the hand
    EXPECT_EQ(ids(ZoneNames::DECK, players[0]), before) << "nothing moves until the chain is answered";
    GameEventStorage done;
    answer({0}, done); // the one card left of the two looked at
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(ids(ZoneNames::HAND, players[0]).contains(before[0]));
    EXPECT_TRUE(ids(ZoneNames::TABLE, players[0]).contains(before[1]));
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCard(before[1])->getTapped());
    EXPECT_EQ(ids(ZoneNames::DECK, players[0]), before.mid(2));

    Command_UndoResolve undo;
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(ids(ZoneNames::DECK, players[0]), before);
}

TEST_F(AttackerCountDigTest, TakingNothingFirstLooksAtTheSameCardsAgain)
{
    attackWithTwoBirds();
    const QList<int> before = ids(ZoneNames::DECK, players[0]);
    GameEventStorage first;
    resolveOffer(first);
    GameEventStorage second;
    answer({}, second);
    GameEventStorage done;
    answer({}, done); // no lands either: both go to the graveyard
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(ids(ZoneNames::DECK, players[0]), before.mid(2));
    EXPECT_TRUE(ids(ZoneNames::GRAVE, players[0]).contains(before[0]));
    EXPECT_TRUE(ids(ZoneNames::GRAVE, players[0]).contains(before[1]));
}

TEST_F(AttackerCountDigTest, OneBirdTakenLeavesNothingForTheSecondDig)
{
    startGame();
    place(players[0], "Test Seeker", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attacker("Test Finch");
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    const QList<int> before = ids(ZoneNames::DECK, players[0]);
    GameEventStorage first;
    resolveOffer(first);
    GameEventStorage done;
    answer({0}, done);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(ids(ZoneNames::HAND, players[0]).contains(before[0]));
    EXPECT_EQ(ids(ZoneNames::DECK, players[0]), before.mid(1));
}

TEST_F(AttackerCountDigTest, TheCountIsOnlyReadableInAnAttackersDeclaredTrigger)
{
    const QMap<QString, QString> svars{{"X", "TriggerObjectsAttackers$Amount"}};
    const auto ability = rules::ScriptAbility::parse("SP$ Dig | DigNum$ X | ChangeNum$ 1");
    EXPECT_TRUE(rules::checkAbilityLink(ability, false, &svars).contains(QStringLiteral("expr:Dig.DigNum")));
    const rules::FaceSupport support = rules::checkSupport(server.library.find("Test Seeker").script->faces[0]);
    for (const auto &line : support.abilities) {
        EXPECT_TRUE(line.supported) << line.source.toStdString() << " " << line.reasons.join(", ").toStdString();
    }
}
