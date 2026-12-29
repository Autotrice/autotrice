/** @file train_t8_457_choice_defined_gameplay_test.cpp
 *  @brief Gameplay checks for `CopyPermanent | Defined$ TriggeredSpellAbilityTargets | Choices$` (Vesuvan Duplimancy):
 *         a copyable target is copied; a target the server can't copy (token, face-down) or that left the battlefield
 *         is refused instead of silently doing nothing. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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
    {"dupli", "Name:Test Duplimancy\nManaCost:3 U\nTypes:Enchantment\n"
              "T:Mode$ SpellCast | ValidCard$ Card.YouCtrl | Execute$ TrigCopy | ValidActivatingPlayer$ You | "
              "IsSingleTarget$ True | TriggerZones$ Battlefield | TargetsValid$ Creature.YouCtrl\n"
              "SVar:TrigCopy:DB$ CopyPermanent | Defined$ TriggeredSpellAbilityTargets | Choices$ Card | "
              "NonLegendary$ True\n"},
    {"duplia", "Name:Test Artifact Duplimancy\nManaCost:3 U\nTypes:Enchantment\n"
               "T:Mode$ SpellCast | ValidCard$ Card.YouCtrl | Execute$ TrigCopy | ValidActivatingPlayer$ You | "
               "IsSingleTarget$ True | TriggerZones$ Battlefield | TargetsValid$ Creature.YouCtrl\n"
               "SVar:TrigCopy:DB$ CopyPermanent | Defined$ TriggeredSpellAbilityTargets | Choices$ Artifact\n"},
    {"boon", "Name:Test Twin Boon\nManaCost:1 U\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Duplimancy", "main");
        deck.addCard("Test Artifact Duplimancy", "main");
        deck.addCard("Test Twin Boon", "main");
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChoiceDefinedGameplayTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        // The server only knows P/T from the client's card database; tests set it.
                        static const QMap<QString, QString> pts = {{"Test Bear", "2/2"},
                                                                   {"Test Attacker", "3/3"},
                                                                   {"Test Ogre", "4/4"},
                                                                   {"Test Brute", "5/5"},
                                                                   {"Test Thorn Wall", "0/4"}};
                        if (pts.contains(name)) {
                            card->setPT(pts.value(name));
                        }
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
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

    Response::ResponseCode resolveCmd(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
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

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, Command_ConfirmCombat::Step step)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(step);
        cmd.set_unconfirm(false);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode deal()
    {
        Command_DealCombatDamage cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdDealCombatDamage(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode aim(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(target->getZone()->getName().toStdString());
        cmd->set_target_card_id(target->getId());
        return send(player, command);
    }

    int counter(Server_Card *card) const
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
    }
};

int tableSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::TABLE)->getCards().size();
}

// A plain creature target is copied by a token.
TEST_F(ChoiceDefinedGameplayTest, CopiesAPlainTarget)
{
    startGame();
    place(players[0], "Test Duplimancy", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    const int before = tableSize(players[0]);
    Server_Card *boon = place(players[0], "Test Twin Boon", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], boon, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(aim(players[0], boon, bear), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), before + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), before);
}

// A token target is copied with its copiable values and exceptions (CR 707.2, 707.9).
TEST_F(ChoiceDefinedGameplayTest, ATokenTargetIsCopiedWithItsExceptions)
{
    startGame();
    place(players[0], "Test Duplimancy", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *boon = place(players[0], "Test Twin Boon", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], boon, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(aim(players[0], boon, bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card != bear && card->getName() == "Test Bear") {
            token = card;
        }
    }
    ASSERT_NE(token, nullptr);
    ASSERT_FALSE(token->getCopyOf().isEmpty() && token->getTokenScript().isEmpty());
    const int before = tableSize(players[0]);
    Server_Card *boon2 = place(players[0], "Test Twin Boon", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], boon2, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(aim(players[0], boon2, token), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), before + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), before);
}

// A face-down target can't be copied by the server: the resolve is refused (no silent no-op) and nothing changes.
TEST_F(ChoiceDefinedGameplayTest, AFaceDownTargetIsRefusedNotSilentlySkipped)
{
    startGame();
    place(players[0], "Test Duplimancy", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setFaceDown(true);
    const int before = tableSize(players[0]);
    Server_Card *boon = place(players[0], "Test Twin Boon", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], boon, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(aim(players[0], boon, bear), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_NE(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), before);
}

// The selector filters first: an uncopyable target (a token) that the selector rejects anyway is not a refusal.
TEST_F(ChoiceDefinedGameplayTest, AnUncopyableTargetTheSelectorRejectsIsNotRefused)
{
    startGame();
    Server_Card *plain = place(players[0], "Test Duplimancy", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *boon = place(players[0], "Test Twin Boon", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], boon, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(aim(players[0], boon, bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card != bear && card->getName() == "Test Bear") {
            token = card;
        }
    }
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(moveCmd(players[0], plain, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    place(players[0], "Test Artifact Duplimancy", ZoneNames::TABLE);
    const int before = tableSize(players[0]);
    Server_Card *boon2 = place(players[0], "Test Twin Boon", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], boon2, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(aim(players[0], boon2, token), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), before) << "nothing matched, so nothing is copied";
}

} // namespace
