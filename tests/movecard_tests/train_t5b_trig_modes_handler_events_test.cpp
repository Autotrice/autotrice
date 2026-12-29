/**
 * @file train_t5b_trig_modes_handler_events_test.cpp
 * @brief Trigger modes whose event an existing handler already performs (T5b handler events): Exiled, PhaseIn /
 *        PhaseOut, Unattached, Fight, Investigated. Made-up cards in Forge syntax.
 * @ingroup Tests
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library; the fixture points it at its test RNG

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
    {"host", "Name:Test Host\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
    {"brawler", "Name:Test Brawler\nManaCost:2\nTypes:Creature Human Warrior\nPT:2/2\n"},
    // Exiled: watches creatures exiled from the battlefield.
    {"leaver", "Name:Test Leaver\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Exiled | Origin$ Battlefield | ValidCard$ Creature.Other | TriggerZones$ Battlefield | "
               "Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // PhaseIn / PhaseOut, both on the card itself.
    {"phaser", "Name:Test Phaser\nManaCost:1 U\nTypes:Creature Spirit\nPT:1/1\n"
               "T:Mode$ PhaseIn | ValidCard$ Card.Self | Execute$ TrigLife\n"
               "T:Mode$ PhaseOut | ValidCard$ Card.Self | Execute$ TrigLife2\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
               "SVar:TrigLife2:DB$ GainLife | LifeAmount$ 2\n"},
    // Unattached: the Equipment itself watches, and ValidObject$ judges the permanent it left.
    {"sticker",
     "Name:Test Sticker\nManaCost:1\nTypes:Artifact Equipment\n"
     "T:Mode$ Unattached | ValidAttachment$ Card.Self | ValidObject$ Permanent | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Fight: the ability makes this creature fight a target creature; the trigger watches creatures you control.
    {"fighty", "Name:Test Fighty\nManaCost:2 G\nTypes:Creature Beast\nPT:3/3\n"
               "A:AB$ Fight | Cost$ 0 | Defined$ Self | ValidTgts$ Creature\n"
               "T:Mode$ Fight | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Investigated: the ability investigates; the trigger watches the investigating player.
    {"inquisitor", "Name:Test Inquisitor\nManaCost:2 W\nTypes:Creature Cleric\nPT:1/1\n"
                   "A:AB$ Investigate | Cost$ 0\n"
                   "T:Mode$ Investigated | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},

    // Countered: a counterspell resolves against a spell; the watcher names the countering cause.
    {"counterspell", "Name:Test Counterspell\nManaCost:1 U\nTypes:Instant\n"
                     "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | Cost$ 0\n"},
    {"plainspell", "Name:Test Plain Spell\nManaCost:0\nTypes:Sorcery\n"
                   "A:SP$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"counterwatch", "Name:Test Counter Watch\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ Countered | ValidCause$ SpellAbility.YouCtrl | ValidSA$ Spell | "
                     "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Connives: the ability connives this creature; the trigger watches creatures you control connive.
    {"conniver", "Name:Test Conniver\nManaCost:2 U\nTypes:Creature Rogue\nPT:1/1\n"
                 "T:Mode$ Connives | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"connivespell", "Name:Test Connive Spell\nManaCost:1 U\nTypes:Sorcery\n"
                     "A:SP$ Connive | ValidTgts$ Creature.YouCtrl | TgtPrompt$ Select target creature you control\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Host", "Test Brawler", "Test Leaver", "Test Phaser", "Test Sticker", "Test Fighty",
                             "Test Inquisitor", "Test Counterspell", "Test Plain Spell", "Test Counter Watch", "Test Conniver", "Test Connive Spell"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerModesHandlerEventsTest : public ::testing::Test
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
        // The fixed-token handler resolves Investigate as a Token link, so the Clue's token script must exist.
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nTypes:Artifact Clue\n");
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

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p card from @p from to @p to.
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

    Response::ResponseCode setPhasedCmd(Server_Player *player, Server_Card *card, bool phasedOut)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrPhasedOut);
        cmd->set_attr_value(phasedOut ? "1" : "0");
        return send(player, command);
    }

    Response::ResponseCode attachCmd(Server_Player *player, Server_Card *attachment, Server_Card *host)
    {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(attachment->getId());
        attach.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(host->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdAttachCard(attach, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Activates ability @p index of @p card, draws its arrow at @p target (if given) and resolves it.
    void activateAndResolve(Server_Player *player, Server_Card *card, int index, Server_Card *target = nullptr)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        ASSERT_EQ(send(player, command), Response::RespOk);
        Server_Card *ability = zone(player, ZoneNames::STACK)->getCards().last();
        if (target) {
            GameCommand arrow;
            auto *create = arrow.MutableExtension(Command_CreateArrow::ext);
            create->set_start_player_id(player->getPlayerId());
            create->set_start_zone(ZoneNames::STACK);
            create->set_start_card_id(ability->getId());
            create->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            create->set_target_zone(target->getZone()->getName().toStdString());
            create->set_target_card_id(target->getId());
            ASSERT_EQ(send(player, arrow), Response::RespOk);
        }
        ASSERT_EQ(resolveCmd(player, ability), Response::RespOk);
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

    /// Resolves every offer on @p player's stack so the next command starts clean.
    void drainOffers(Server_Player *player)
    {
        for (Server_Card *offer : offers(player)) {
            ASSERT_EQ(resolveCmd(player, offer), Response::RespOk);
        }
    }
};

TEST_F(TriggerModesHandlerEventsTest, ExiledOffersWhenACreatureIsExiledFromTheBattlefield)
{
    startGame();
    place(players[0], "Test Leaver", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Host", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::TABLE, ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModesHandlerEventsTest, ExiledDoesNotOfferForAnotherOrigin)
{
    startGame();
    place(players[0], "Test Leaver", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Host", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::EXILE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerModesHandlerEventsTest, PhasingByHandOffersPhaseOutThenPhaseIn)
{
    startGame();
    Server_Card *phaser = place(players[0], "Test Phaser", ZoneNames::TABLE);
    ASSERT_NE(phaser, nullptr);
    ASSERT_EQ(setPhasedCmd(players[0], phaser, true), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Phaser");
    drainOffers(players[0]);
    ASSERT_EQ(setPhasedCmd(players[0], phaser, false), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModesHandlerEventsTest, UnattachedOffersWhenTheHostLeaves)
{
    startGame();
    Server_Card *host = place(players[0], "Test Host", ZoneNames::TABLE);
    Server_Card *sticker = place(players[0], "Test Sticker", ZoneNames::TABLE);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(sticker, nullptr);
    ASSERT_EQ(attachCmd(players[0], sticker, host), Response::RespOk);
    ASSERT_EQ(sticker->getParentCard(), host);
    ASSERT_EQ(moveCmd(players[0], host, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModesHandlerEventsTest, UnattachedOffersWhenTheAttachmentItselfLeaves)
{
    startGame();
    Server_Card *host = place(players[0], "Test Host", ZoneNames::TABLE);
    Server_Card *sticker = place(players[0], "Test Sticker", ZoneNames::TABLE);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(sticker, nullptr);
    ASSERT_EQ(attachCmd(players[0], sticker, host), Response::RespOk);
    ASSERT_EQ(sticker->getParentCard(), host);
    ASSERT_EQ(moveCmd(players[0], sticker, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the Equipment that left sees itself become unattached, once";
}

TEST_F(TriggerModesHandlerEventsTest, ConnivesOffersWhenAConniveStopsForTheDiscard)
{
    startGame();
    Server_Card *conniver = place(players[0], "Test Conniver", ZoneNames::TABLE);
    ASSERT_NE(conniver, nullptr);
    Server_Card *spell = place(players[0], "Test Connive Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    // An empty hand: the connive draws one card and discards it without asking, but it still takes the paused path.
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move}, zone(players[0], ZoneNames::EXILE), 0, 0),
                  Response::RespOk);
    }
    ASSERT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().isEmpty());
    GameCommand arrow;
    auto *create = arrow.MutableExtension(Command_CreateArrow::ext);
    create->set_start_player_id(players[0]->getPlayerId());
    create->set_start_zone(ZoneNames::STACK);
    create->set_start_card_id(spell->getId());
    create->set_target_player_id(players[0]->getPlayerId());
    create->set_target_zone(ZoneNames::TABLE);
    create->set_target_card_id(conniver->getId());
    ASSERT_EQ(send(players[0], arrow), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModesHandlerEventsTest, FightOffersForTheFightingCreature)
{
    startGame();
    Server_Card *fighty = place(players[0], "Test Fighty", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Host", ZoneNames::TABLE);
    ASSERT_NE(fighty, nullptr);
    ASSERT_NE(bear, nullptr);
    activateAndResolve(players[0], fighty, 0, bear);
    EXPECT_EQ(fighty->getDamage(), 2) << "the bear fought back";
    EXPECT_EQ(bear->getZone()->getName(), ZoneNames::GRAVE);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModesHandlerEventsTest, CounteredOffersForTheCounteringPlayer)
{
    startGame();
    place(players[0], "Test Counter Watch", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Plain Spell", ZoneNames::STACK);
    Server_Card *counter = place(players[0], "Test Counterspell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(counter, nullptr);
    GameCommand arrow;
    auto *create = arrow.MutableExtension(Command_CreateArrow::ext);
    create->set_start_player_id(players[0]->getPlayerId());
    create->set_start_zone(ZoneNames::STACK);
    create->set_start_card_id(counter->getId());
    create->set_target_player_id(players[0]->getPlayerId());
    create->set_target_zone(ZoneNames::STACK);
    create->set_target_card_id(spell->getId());
    ASSERT_EQ(send(players[0], arrow), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], counter), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModesHandlerEventsTest, InvestigatedOffersForTheInvestigatingPlayer)
{
    startGame();
    Server_Card *inquisitor = place(players[0], "Test Inquisitor", ZoneNames::TABLE);
    ASSERT_NE(inquisitor, nullptr);
    activateAndResolve(players[0], inquisitor, 0);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

} // namespace
