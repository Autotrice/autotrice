/** @file t8_746_copyspell_retarget_choices_test.cpp
 *  @brief CopySpellAbility DefinedTarget$ Self (Ivy, Gleeful Spellthief): the copy is aimed at the trigger's source.
 *         Other DefinedTarget$ forms stay manual. Made-up scripts only.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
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
#include <libcockatrice/rules/trigger_spellcast.h>
#include <libcockatrice/rules/turn_history.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                notices.append(notice.notice_type());
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    refusals.append(QString::fromStdString(notice.reason()));
                }
            }
        }
    }
    QList<int> notices;
    QStringList refusals;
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
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"twin", "Name:Test Twin\nManaCost:U U\nTypes:Instant\n"
             "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell | MayChooseTarget$ True\n"},
    {"twinstant",
     "Name:Test Twin Instant\nManaCost:U U\nTypes:Instant\n"
     "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Instant | MayChooseTarget$ True\n"},
    {"rite", "Name:Test Rite\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"twin_ctrl",
     "Name:Test Twin Ctrl\nManaCost:U U\nTypes:Instant\n"
     "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell | Controller$ NextOpponentToYourLeft\n"},
    {"mimic", "Name:Test Mimic\nManaCost:U U\nTypes:Instant\n"
              "A:SP$ CopySpellAbility | ValidTgts$ Card | TargetType$ Spell | MayChooseTarget$ True\n"},
    {"echo",
     "Name:Test Echo\nManaCost:2 U\nTypes:Enchantment\n"
     "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigCopy\n"
     "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True\n"},
    {"gainer",
     "Name:Test Gainer\nManaCost:1 W\nTypes:Enchantment\n"
     "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"resonator", "Name:Test Resonator\nManaCost:2\nTypes:Artifact\n"
                  "A:AB$ CopySpellAbility | Cost$ 2 T | TargetType$ Triggered.YouCtrl | ValidTgts$ Card,Emblem | "
                  "MayChooseTarget$ True\n"},
    // Both faces have a cast trigger at index 0 with a different effect: a copy of the back face's offer must run the
    // back face's line, not the front face's at the same index.
    {"herald", "Name:Test Herald\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
               "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | TriggerZones$ "
               "Battlefield | Execute$ FrontGain\n"
               "SVar:FrontGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
               "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Herald Back\nTypes:Creature Human\nPT:1/1\n"
               "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | TriggerZones$ "
               "Battlefield | Execute$ BackGain\n"
               "SVar:BackGain:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"},
    {"chorus",
     "Name:Test Chorus\nManaCost:2 U\nTypes:Enchantment\n"
     "T:Mode$ SpellCast | ValidCard$ Instant | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigEach\n"
     "SVar:TrigEach:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | CopyForEachCanTarget$ Creature\n"},
    {"growth",
     "Name:Test Growth\nManaCost:G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | NumDef$ +3\n"},
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Creature Human\nPT:1/1\n"
               "S:Mode$ CantTarget | ValidTarget$ Creature.Self | ValidSA$ Spell | Description$ Cant be targeted.\n"},
    {"ivy", "Name:Test Ivy\nManaCost:G U\nTypes:Legendary Creature Faerie Rogue\nPT:2/1\n"
            "T:Mode$ SpellCast | TriggerZones$ Battlefield | IsSingleTarget$ True | TargetsValid$ "
            "Creature.Other+inZoneBattlefield | "
            "Execute$ TrigCopyTarget | OptionalDecider$ You\n"
            "SVar:TrigCopyTarget:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | DefinedTarget$ Self\n"},
    {"ivyplain",
     "Name:Test Ivy Plain\nManaCost:G U\nTypes:Creature Faerie\nPT:2/1\n"
     "T:Mode$ SpellCast | TriggerZones$ Battlefield | Execute$ TrigCopyTarget\n"
     "SVar:TrigCopyTarget:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | DefinedTarget$ Targeted\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"spiritmimic", "Name:Test Spirit Mimic\nManaCost:U U\nTypes:Instant\n"
                    "A:SP$ CopySpellAbility | ValidTgts$ Card | TargetType$ Spell | SetPower$ 1 | SetToughness$ 1 | "
                    "AddTypes$ Spirit | SetColor$ Red\n"},
    {"fork", "Name:Test Fork\nManaCost:1 R R\nTypes:Instant\n"
             "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell | SetColor$ Red\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bolt",      "Test Twin",     "Test Twin Instant", "Test Twin Instant", "Test Rite",
                             "Test Twin Ctrl", "Test Mimic",    "Test Spirit Mimic", "Test Echo",         "Test Gainer",
                             "Test Resonator", "Test Herald",   "Test Bear",         "Test Bear",         "Test Bear",
                             "Test Fork",      "Test Chorus",   "Test Growth",       "Test Warden",       "Test Bolt",
                             "Test Ivy",       "Test Ivy Plain"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopySpellTest : public ::testing::Test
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card ? card->getId() : -1);
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int index = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// Shows @p face on @p card, as the client's face attribute does.
    Response::ResponseCode setFace(Server_Player *player, Server_Card *card, const QString &face)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrActiveFace);
        cmd->set_attr_value(face.toStdString());
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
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
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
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

    /// An arrow from @p source on @p from's stack to a card (on whatever zone it is in) or, with no card, to @p to.
    Response::ResponseCode arrowTo(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (target) {
            cmd->set_target_zone(target->getZone()->getName().toStdString());
            cmd->set_target_card_id(target->getId());
        }
        return send(from, command);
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// The server's refusals sent to the first player, for a failing assertion's message.
    QString refusalText() const
    {
        return uis[0] ? uis[0]->refusals.join(QStringLiteral("; ")) : QString();
    }

    static QList<Server_Arrow *> arrowsFrom(Server_Player *player, const Server_Card *card)
    {
        QList<Server_Arrow *> result;
        for (Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() == card) {
                result.append(arrow);
            }
        }
        return result;
    }
};

TEST_F(CopySpellTest, DefinedTargetSelfAimsTheCopyAtTheTriggerSource)
{
    startGame();
    Server_Card *ivy = place(players[0], "Test Ivy", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *growth = place(players[0], "Test Growth", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {growth}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], growth, players[0], bear), Response::RespOk);
    const QList<Server_Card *> found = offers(players[0]);
    ASSERT_EQ(found.size(), 1);
    ASSERT_EQ(resolveCmd(players[0], found.first()), Response::RespOk) << refusalText().toStdString();
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], copies.first());
    ASSERT_EQ(arrows.size(), 1);
    EXPECT_EQ(arrows.first()->getTargetItem(), ivy);
    EXPECT_EQ(arrowsFrom(players[0], growth).size(), 1) << "the original keeps its own target";
}

TEST_F(CopySpellTest, DefinedTargetSelfIsUndoneAsOneUnit)
{
    startGame();
    place(players[0], "Test Ivy", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *growth = place(players[0], "Test Growth", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {growth}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], growth, players[0], bear), Response::RespOk);
    const int arrowsBefore = players[0]->getArrows().size();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    ASSERT_EQ(copiesOn(players[0]).size(), 1);
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
    EXPECT_EQ(players[0]->getArrows().size(), arrowsBefore) << "the copy's arrow went with it";
}

TEST_F(CopySpellTest, DefinedTargetSelfIsSupportedAndOtherFormsStayManual)
{
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(reasons("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | DefinedTarget$ Self").isEmpty());
    EXPECT_TRUE(reasons("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | DefinedTarget$ Targeted")
                    .contains("param:CopySpellAbility.DefinedTarget"));
    EXPECT_TRUE(reasons("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Controller$ You | "
                        "DefinedTarget$ OppNonTriggeredSpellAbilityTargetsOrController")
                    .contains("param:CopySpellAbility.DefinedTarget"));
}

} // namespace
