/** @file spell_cast_triggers_test.cpp
 *  @brief SpellCast triggers offered when a card is cast from a hand (TRIG-S4b).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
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
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                notices.append(notice.notice_type());
                noticeEvents.append(notice);
            }
        }
    }
    QList<int> notices;
    QList<Event_GameLogNotice> noticeEvents;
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

std::string swarmScript()
{
    std::string text = "Name:Test Swarm Watcher\nManaCost:B\nTypes:Artifact\n";
    for (int i = 0; i < 30; ++i) {
        text += "T:Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigLife\n";
    }
    return text + "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";
}

const std::string kSwarm = swarmScript();

const char *kScripts[][2] = {
    {"prowess", "Name:Test Prowess Bell\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | "
                "TriggerZones$ Battlefield | Execute$ TrigLife | TriggerDescription$ Whenever you cast an instant or "
                "sorcery spell, gain 1 life.\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"any", "Name:Test Any Watcher\nManaCost:2\nTypes:Artifact\n"
            "T:Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigLife\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"red", "Name:Test Red Watcher\nManaCost:2\nTypes:Artifact\n"
            "T:Mode$ SpellCast | ValidCard$ Card.Red | ValidActivatingPlayer$ Opponent | TriggerZones$ Battlefield | "
            "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"colorless", "Name:Test Colorless Watcher\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ SpellCast | ValidCard$ Card.Colorless | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"multi", "Name:Test Multi Watcher\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ SpellCast | ValidCard$ Card.MultiColor | TriggerZones$ Battlefield | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"mine", "Name:Test Turn Watcher\nManaCost:2\nTypes:Artifact\n"
             "T:Mode$ SpellCast | ValidCard$ Card | PlayerTurn$ True | TriggerZones$ Battlefield | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"odd", "Name:Test Odd Watcher\nManaCost:2\nTypes:Artifact\n"
            "T:Mode$ SpellCast | ValidCard$ Card.wasCastFromExile | TriggerZones$ Battlefield | Execute$ TrigLife\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"badchain", "Name:Test Bad Chain Watcher\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigOdd\n"
                 "SVar:TrigOdd:DB$ Bogus\n"},
    {"selfcast", "Name:Test Storm Spell\nManaCost:R\nTypes:Instant\n"
                 "T:Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    {"ritual", "Name:Test Ritual\nManaCost:1 B\nTypes:Sorcery\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\n"},
    {"gold", "Name:Test Gold\nManaCost:R G\nTypes:Creature Elemental\nPT:2/2\n"},
    {"devoid", "Name:Test Devoid\nManaCost:3 U\nColors:colorless\nTypes:Creature Eldrazi\nPT:3/3\n"},
    {"growth", "Name:Test Growth\nManaCost:G\nTypes:Instant\n"},
    // MANA-SPENT-TRIGGER: mana tagged with `TriggersWhenSpent$`; the made-up spells are paid by Command_PayCost.
    {"spentdraw", "Name:Test Spent Draw\nManaCost:2 G\nTypes:Legendary Creature Elf Druid\nPT:1/2\n"
                  "A:AB$ Mana | Cost$ T | Produced$ G | TriggersWhenSpent$ TrigSpent\n"
                  "SVar:TrigSpent:Mode$ SpellCast | ValidCard$ Card.cmcGE6 | ValidActivatingPlayer$ You | "
                  "Execute$ TrigDraw | TriggerDescription$ When you spend this mana, draw a card.\n"
                  "SVar:TrigDraw:DB$ Draw\n"},
    {"spentlife", "Name:Test Spent Life\nManaCost:2 G\nTypes:Creature Dragon\nPT:1/2\n"
                  "A:AB$ Mana | Cost$ T | Produced$ G | TriggersWhenSpent$ TrigSpent\n"
                  "SVar:TrigSpent:Mode$ SpellCast | ValidCard$ Creature.Dragon | ValidActivatingPlayer$ You | "
                  "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"},
    {"spentscry", "Name:Test Spent Scry\nManaCost:2\nTypes:Artifact\n"
                  "A:AB$ Mana | Cost$ T | Produced$ G | TriggersWhenSpent$ TrigSpent\n"
                  "SVar:TrigSpent:Mode$ SpellCast | ValidCard$ Creature.Dragon | ValidActivatingPlayer$ You | "
                  "Execute$ TrigScry\nSVar:TrigScry:DB$ Scry | ScryNum$ 2\n"},
    // t8-1005: mana whose line is SpellAbilityCast (Sunken Palace), copying the spell or ability it was spent on.
    {"palace", "Name:Test Palace\nTypes:Land Cave\n"
               "A:AB$ Mana | Cost$ T | Produced$ R | TriggersWhenSpent$ TrigCopy\n"
               "SVar:TrigCopy:Mode$ SpellAbilityCast | ValidSA$ Spell,Activated | ValidActivatingPlayer$ You | "
               "Execute$ TrigCopyMain\n"
               "SVar:TrigCopyMain:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True\n"},
    {"pinger", "Name:Test Pinger\nManaCost:2\nTypes:Artifact\nA:AB$ GainLife | Cost$ 1 | LifeAmount$ 1\n"},
    {"filter", "Name:Test Filter\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ 1 | Produced$ G\n"},
    // t8-1004: the Animate (Andrios) and Token (The Unluckiest Planeswalker) spent-mana bodies.
    {"spentanimate", "Name:Test Spent Animate\nManaCost:2 G\nTypes:Legendary Artifact Creature Wizard\nPT:4/3\n"
                     "A:AB$ Mana | Cost$ T | Produced$ G | TriggersWhenSpent$ TrigChange\n"
                     "SVar:TrigChange:Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ You | "
                     "Execute$ TrigAnimate\n"
                     "SVar:TrigAnimate:DB$ Animate | Defined$ TriggeredCard | Duration$ Permanent | Power$ 4 | "
                     "Toughness$ 3\n"},
    {"spenttoken", "Name:Test Spent Token\nManaCost:2 R\nTypes:Legendary Planeswalker\nLoyalty:4\n"
                   "A:AB$ Mana | Cost$ T | Produced$ G | TriggersWhenSpent$ TrigToken\n"
                   "SVar:TrigToken:Mode$ SpellCast | ValidCard$ Aura | Execute$ TrigTokenMain\n"
                   "SVar:TrigTokenMain:DB$ Token | TokenScript$ r_1_1_gremlin | TokenOwner$ You\n"},
    {"auraspell", "Name:Test Aura Spell\nManaCost:1 G\nTypes:Enchantment Aura\nK:Enchant creature\n"
                  "A:SP$ Attach | Cost$ 1 G | ValidTgts$ Creature | AILogic$ Pump\n"},
    {"bigspell", "Name:Test Big Spell\nManaCost:5 G\nTypes:Sorcery\n"},
    {"midspell", "Name:Test Mid Spell\nManaCost:4 G\nTypes:Sorcery\n"},
    {"dragon", "Name:Test Dragon\nManaCost:1 G\nTypes:Creature Dragon\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"second",
     "Name:Test Second Bell\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ SpellCast | ValidCard$ Card.YouCtrl | ValidActivatingPlayer$ You | ActivatorThisTurnCast$ EQ2 | "
     "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"opp_second", "Name:Test Tax Bell\nManaCost:3\nTypes:Artifact\n"
                   "T:Mode$ SpellCast | ValidActivatingPlayer$ Opponent | ActivatorThisTurnCast$ EQ2 | "
                   "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"first_inst", "Name:Test First Instant Bell\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ SpellCast | ValidCard$ Instant | ValidActivatingPlayer$ You | ActivatorThisTurnCast$ EQ1 | "
                   "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"more_inst", "Name:Test Extra Instant Bell\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ SpellCast | ValidCard$ Instant | ValidActivatingPlayer$ Player.Opponent | "
                  "ActivatorThisTurnCast$ GT1 | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // An Adventure spell is the Adventure half; the creature half is not one.
    // Its front face's "when you cast this spell" must not fire for the Adventure half.
    {"questknight", "Name:Test Questing Knight\nManaCost:2 W\nTypes:Creature Human Knight\nPT:2/2\n"
                    "T:Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigSelf\n"
                    "SVar:TrigSelf:DB$ GainLife | LifeAmount$ 1\n"
                    "AlternateMode:Adventure\n\nALTERNATE\n\nName:Test Quest\nManaCost:W\nTypes:Instant Adventure\n"
                    "A:SP$ GainLife | LifeAmount$ 2 | Defined$ You\n"},
    // SpellCastOrCopy listens for copies too; SpellCast does not.
    {"castorcopy", "Name:Test Cast Or Copy Watcher\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ SpellCastOrCopy | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"copyspell", "Name:Test Copy Spell\nManaCost:1 U\nTypes:Instant\n"
                  "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell | MayChooseTarget$ True\n"},
    {"spellcopywatcher", "Name:Test Spell Copy Watcher\nManaCost:2\nTypes:Artifact\n"
                         "T:Mode$ SpellCopy | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                         "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Prowess Bell",
                             "Test Any Watcher",
                             "Test Red Watcher",
                             "Test Colorless Watcher",
                             "Test Multi Watcher",
                             "Test Turn Watcher",
                             "Test Odd Watcher",
                             "Test Bad Chain Watcher",
                             "Test Storm Spell",
                             "Test Swarm Watcher",
                             "Test Second Bell",
                             "Test Tax Bell",
                             "Test First Instant Bell",
                             "Test Extra Instant Bell",
                             "Test Mystery Spell",
                             "Test Bolt",
                             "Test Ritual",
                             "Test Bear",
                             "Test Rock",
                             "Test Gold",
                             "Test Devoid",
                             "Barrage Tyrant",
                             "Fungal Plots",
                             "Test Growth",
                             "Defiler of Vigor",
                             "Test Questing Knight",
                             "Test Cast Or Copy Watcher",
                             "Test Copy Spell",
                             "Test Spell Copy Watcher",
                             "Test Spent Draw",
                             "Test Spent Life",
                             "Test Spent Scry",
                             "Test Spent Animate",
                             "Test Spent Token",
                             "Test Aura Spell",
                             "Test Big Spell",
                             "Test Mid Spell",
                             "Test Palace",
                             "Test Pinger",
                             "Test Filter",
                             "Test Dragon"}) {
        deck.addCard(name, "main");
    }
    deck.addCard("Decimator of the Provinces", "main"); // SPELLCAST-SELF: a real "when you cast this spell" card
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Rock", "main");
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bolt", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SpellCastTriggersTest : public ::testing::Test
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
    bool haveDefiler = false;
    bool haveTyrant = false;
    bool haveDecimator = false;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
        QFile defiler(folder + "/d/defiler_of_vigor.txt");
        if (!folder.isEmpty() && defiler.open(QIODevice::ReadOnly)) {
            server.library.addScript("defiler", QString::fromUtf8(defiler.readAll()));
            QFile plots(folder + "/f/fungal_plots.txt");
            if (plots.open(QIODevice::ReadOnly)) {
                server.library.addScript("plots", QString::fromUtf8(plots.readAll()));
            }
            haveDefiler = true;
        }
        QFile tyrant(folder + "/b/barrage_tyrant.txt"); // KW-DEVOID: a real K:Devoid card with no Colors: line
        if (!folder.isEmpty() && tyrant.open(QIODevice::ReadOnly)) {
            server.library.addScript("tyrant", QString::fromUtf8(tyrant.readAll()));
            haveTyrant = true;
        }
        QFile decimator(folder + "/d/decimator_of_the_provinces.txt");
        if (!folder.isEmpty() && decimator.open(QIODevice::ReadOnly)) {
            server.library.addScript("decimator", QString::fromUtf8(decimator.readAll()));
            haveDecimator = true;
        }
        server.library.addScript("swarm", QString::fromStdString(kSwarm));
        server.library.addTokenScript("r_1_1_gremlin", "Name:Gremlin Token\nManaCost:no cost\nColors:red\n"
                                                       "Types:Creature Gremlin\nPT:1/1\n");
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

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to, optionally cast as @p
    /// activeFace.
    Response::ResponseCode moveCmd(Server_Player *player,
                                   Server_Card *card,
                                   const char *from,
                                   const char *to,
                                   int faceDown = -1,
                                   const QString &activeFace = {})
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
        if (!activeFace.isEmpty()) {
            item->set_active_face(activeFace.toStdString());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        resolveFromUnder(player, command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A client's Command_ResolveCard, so the command's trigger offers run.
    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        GameEventStorage ges;
        resolveFromUnder(player, command, ges);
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

    /// A client's Command_PayCost of @p spell with the given mana sources tapped.
    Response::ResponseCode payWith(Server_Player *player, Server_Card *spell, const QList<Server_Card *> &sources)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PayCost::ext);
        cmd->set_card_id(spell->getId());
        for (Server_Card *source : sources) {
            cmd->add_sources()->set_card_id(source->getId());
        }
        GameEventStorage ges;
        resolveFromUnder(player, command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A client's Command_TapForMana of ability @p abilityIndex of @p card, floating its mana.
    Response::ResponseCode tapForMana(Server_Player *player, Server_Card *card, int abilityIndex = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(abilityIndex);
        GameEventStorage ges;
        resolveFromUnder(player, command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A client's Command_UndoMana, taking back the most recent tap or payment.
    Response::ResponseCode undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdUndoMana(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Server_Card *onStack(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getName() == name && !card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Casts @p spellName, then pays it with @p source and as many Forests as the rest of its cost needs.
    Server_Card *castAndPay(const QString &spellName, Server_Card *source, int forests)
    {
        EXPECT_EQ(cast(players[0], spellName), Response::RespOk);
        Server_Card *spell = onStack(players[0], spellName);
        if (!spell) {
            ADD_FAILURE() << "not cast";
            return nullptr;
        }
        if (source) {
            source->setSummoningSick(false);
        }
        QList<Server_Card *> sources{source};
        for (int i = 0; i < forests; ++i) {
            sources.append(place(players[0], "Forest", ZoneNames::TABLE));
        }
        EXPECT_EQ(payWith(players[0], spell, sources), Response::RespOk) << "pay";
        return spell;
    }

    /// A client's Command_ActivateAbility of ability @p index of @p card, the cost left unpaid.
    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(false);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdActivateAbility(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// The activated abilities of @p name on @p player's stack (an ability copy included).
    static QList<Server_Card *> abilitiesOnStack(Server_Player *player, const QString &name)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedAbility() && card->getName() == name) {
                result.append(card);
            }
        }
        return result;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }
};

TEST_F(SpellCastTriggersTest, CastingOffersMatchingWatchersOnEachControllersStack)
{
    startGame();
    Server_Card *bell = place(players[0], "Test Prowess Bell", ZoneNames::TABLE);
    place(players[1], "Test Any Watcher", ZoneNames::TABLE);

    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Prowess Bell");
    EXPECT_EQ(mine[0]->getOfferedTrigger(), 0);
    EXPECT_EQ(mine[0]->getOfferedTriggerSource(), bell);
    ASSERT_EQ(offers(players[1]).size(), 1) << "each player's watcher sees every spell";
    EXPECT_EQ(noticeCount(Event_GameLogNotice::TRIGGER_OFFERED), 2) << "one notice per offer";

    // A creature spell is not an instant or sorcery: only the any-spell watcher is offered.
    ASSERT_EQ(cast(players[0], "Test Bear"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[1]).size(), 2);

    // The offer resolves and leaves the stack; the spell stays where it was cast.
    Command_ResolveCard cmd;
    cmd.set_card_id(mine[0]->getId());
    GameEventStorage ges;
    resolveFromUnder(players[0], cmd.card_id(), ges);
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(SpellCastTriggersTest, ActivatingPlayerFilterSeparatesYouFromOpponents)
{
    startGame();
    place(players[0], "Test Prowess Bell", ZoneNames::TABLE);
    place(players[1], "Test Red Watcher", ZoneNames::TABLE);

    ASSERT_EQ(cast(players[1], "Test Bolt"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "an opponent's instant is not 'you cast'";
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "the red watcher wants an opponent's spell";

    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[1]).size(), 1) << "an opponent cast a red spell";
}

TEST_F(SpellCastTriggersTest, ColourTermsUseTheScriptsColoursOrManaCost)
{
    startGame();
    place(players[0], "Test Red Watcher", ZoneNames::TABLE);
    place(players[1], "Test Colorless Watcher", ZoneNames::TABLE);
    place(players[2], "Test Multi Watcher", ZoneNames::TABLE);

    ASSERT_EQ(cast(players[1], "Test Bear"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "green";
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "not colourless";
    EXPECT_TRUE(offers(players[2]).isEmpty()) << "one colour";

    ASSERT_EQ(cast(players[1], "Test Rock"), Response::RespOk);
    EXPECT_EQ(offers(players[1]).size(), 1) << "an artifact with generic cost is colourless";
    ASSERT_EQ(cast(players[1], "Test Devoid"), Response::RespOk);
    EXPECT_EQ(offers(players[1]).size(), 2) << "Colors:colorless overrides the blue in its cost";
    EXPECT_TRUE(offers(players[2]).isEmpty());

    ASSERT_EQ(cast(players[1], "Test Gold"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "red and green is red";
    EXPECT_EQ(offers(players[2]).size(), 1) << "two colours";
    EXPECT_EQ(offers(players[1]).size(), 2);
}

TEST_F(SpellCastTriggersTest, TurnFilterIsAboutTheWatchersController)
{
    startGame();
    place(players[0], "Test Turn Watcher", ZoneNames::TABLE);
    place(players[1], "Test Turn Watcher", ZoneNames::TABLE);
    ASSERT_EQ(cast(players[1], "Test Rock"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "player 0's turn";
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(SpellCastTriggersTest, OnlyCastsOntoTheStackOffer)
{
    startGame();
    place(players[0], "Test Any Watcher", ZoneNames::TABLE);
    Server_Card *rock = place(players[0], "Test Rock", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], rock, ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    Server_Card *rock2 = place(players[0], "Test Rock", ZoneNames::GRAVE);
    ASSERT_EQ(moveCmd(players[0], rock2, ZoneNames::GRAVE, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "a cast from the graveyard offers (W10-SPELLCAST)";
    ASSERT_EQ(moveCmd(players[0], rock2, ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);
    Server_Card *rock3 = place(players[0], "Test Rock", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], rock3, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "hand to battlefield is not a cast";
    // A hand cast offers once more.
    Server_Card *rock4 = place(players[0], "Test Rock", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], rock4, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], rock4, ZoneNames::STACK, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 2) << "reordering on the stack is not a cast";
}

TEST_F(SpellCastTriggersTest, NothingOfferedForUnsupportedShapes)
{
    startGame();
    place(players[0], "Test Any Watcher", ZoneNames::TABLE);
    place(players[0], "Test Odd Watcher", ZoneNames::TABLE);
    place(players[0], "Test Bad Chain Watcher", ZoneNames::TABLE);
    ASSERT_EQ(cast(players[0], "Test Bear"), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1)
        << "only the supported watcher; ValidCard$ wasCastFromExile and a Bogus chain stay manual";
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Any Watcher");
}

// A face-down cast is still a cast (CR 702.37c): watchers see a nameless 2/2 creature spell, and never the hidden
// face's own triggers.
TEST_F(SpellCastTriggersTest, FaceDownCastOffersWatchersAsANamelessCreatureSpell)
{
    startGame();
    place(players[0], "Test Any Watcher", ZoneNames::TABLE);
    place(players[0], "Test Prowess Bell", ZoneNames::TABLE);
    ASSERT_EQ(cast(players[0], "Test Bear", 1), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1) << "the any-spell watcher sees it; an instant-or-sorcery watcher does not";
    EXPECT_EQ(mine[0]->getName(), "Test Any Watcher");
}

TEST_F(SpellCastTriggersTest, NoOfferWithoutTheFlag)
{
    startGame(false);
    place(players[0], "Test Any Watcher", ZoneNames::TABLE);
    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(SpellCastTriggersTest, TheSpellsOwnTriggerIsOfferedFromTheStack)
{
    startGame();
    ASSERT_EQ(cast(players[0], "Test Storm Spell"), Response::RespOk);
    // SPELLCAST-SELF: the spell on the stack watches for its own "when you cast this spell" trigger.
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Storm Spell");
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "only the caster is offered it";
    ASSERT_EQ(cast(players[1], "Test Bolt"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "another spell's cast does not set it off again";
}

TEST_F(SpellCastTriggersTest, TheSpellsOwnTriggerNeedsAutomation)
{
    startGame(false);
    ASSERT_EQ(cast(players[0], "Test Storm Spell"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(SpellCastTriggersTest, RealWhenYouCastThisSpellCardOffersItsTriggerAndResolves)
{
    startGame();
    if (!haveDecimator) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(cast(players[0], "Decimator of the Provinces"), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Decimator of the Provinces");
    Command_ResolveCard cmd;
    cmd.set_card_id(mine[0]->getId());
    GameEventStorage ges;
    resolveFromUnder(players[0], cmd.card_id(), ges);
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    Command_UndoResolve undo;
    GameEventStorage undoGes;
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "undo brings the offer back";
}

TEST_F(SpellCastTriggersTest, FloodCapLimitsOneCast)
{
    startGame();
    place(players[0], "Test Swarm Watcher", ZoneNames::TABLE);
    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 25);
    EXPECT_EQ(noticeCount(Event_GameLogNotice::TRIGGER_FLOOD_CAPPED), 1);
}

TEST_F(SpellCastTriggersTest, SecondSpellTriggerFiresOnlyOnSecondCastAndResetsNextTurn)
{
    startGame();
    place(players[0], "Test Second Bell", ZoneNames::TABLE);

    ASSERT_EQ(cast(players[0], "Test Rock"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "first spell does not trigger EQ2";

    ASSERT_EQ(cast(players[0], "Test Bear"), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "second spell triggers EQ2";
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Second Bell");

    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "third spell does not trigger EQ2 again";

    // Next turn clears per-player cast counts so the second spell of the new turn offers again.
    game->nextTurn();
    ASSERT_EQ(cast(players[0], "Test Rock"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(cast(players[0], "Test Bear"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 2);
}

TEST_F(SpellCastTriggersTest, OpponentSecondSpellWithOmittedValidCardCountsPerPlayer)
{
    startGame();
    place(players[0], "Test Tax Bell", ZoneNames::TABLE);

    // Player 1 casts one spell and player 2 casts one spell: neither reached their own second spell.
    ASSERT_EQ(cast(players[1], "Test Rock"), Response::RespOk);
    ASSERT_EQ(cast(players[2], "Test Rock"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());

    // Player 1's own second spell triggers the opponent watcher.
    ASSERT_EQ(cast(players[1], "Test Bear"), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Tax Bell");
}

TEST_F(SpellCastTriggersTest, FilteredTurnCastCountOnlyCountsMatchingSpells)
{
    startGame();
    place(players[0], "Test First Instant Bell", ZoneNames::TABLE);
    place(players[1], "Test Extra Instant Bell", ZoneNames::TABLE);

    // Casting a creature does not consume the first-instant slot.
    ASSERT_EQ(cast(players[0], "Test Bear"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(offers(players[1]).isEmpty());

    // First instant triggers EQ1 for player 0, not GT1 for player 1.
    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_TRUE(offers(players[1]).isEmpty());

    // Second instant triggers GT1 for player 1, not EQ1 again for player 0.
    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(offers(players[1]).size(), 1);
    EXPECT_EQ(offers(players[1])[0]->getName(), "Test Extra Instant Bell");
}

TEST_F(SpellCastTriggersTest, MultiCardMoveCastEvaluatesCountsInOrder)
{
    startGame();
    place(players[0], "Test First Instant Bell", ZoneNames::TABLE);
    place(players[0], "Test Second Bell", ZoneNames::TABLE);

    Server_Card *first = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *second = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);

    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(first->getId());
    cmd->mutable_cards_to_move()->add_card()->set_card_id(second->getId());
    cmd->set_target_player_id(players[0]->getPlayerId());
    cmd->set_target_zone(ZoneNames::STACK);
    cmd->set_x(0);
    cmd->set_y(0);
    GameEventStorage ges;
    resolveFromUnder(players[0], command, ges);
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ges.sendToGame(game);

    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 2);
    EXPECT_EQ(offered[0]->getName(), "Test First Instant Bell");
    EXPECT_EQ(offered[1]->getName(), "Test Second Bell");
}

TEST_F(SpellCastTriggersTest, UnknownEarlierSpellStaysManualForTypedTurnCastFilter)
{
    startGame();
    place(players[0], "Test First Instant Bell", ZoneNames::TABLE);
    place(players[0], "Test Second Bell", ZoneNames::TABLE);

    // An unscripted card has unknown types: it counts toward `Card.YouCtrl` (EQ2),
    // but keeps the typed `Instant` EQ1 watcher safely manual.
    ASSERT_EQ(cast(players[0], "Test Mystery Spell"), Response::RespOk);
    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);

    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1);
    EXPECT_EQ(offered[0]->getName(), "Test Second Bell");
}

} // namespace

// Defiler of Vigor's real script: "Whenever you cast a green permanent spell, put a +1/+1 counter on each creature you
// control." The optional-cost static is unsupported and does not matter: abilities are judged one at a time.
TEST_F(SpellCastTriggersTest, GreenPermanentCastWatcherPutsCountersOnEachCreature)
{
    startGame();
    if (!haveDefiler) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    Server_Card *defiler = place(players[0], "Defiler of Vigor", ZoneNames::TABLE);
    Server_Card *rock = place(players[0], "Test Devoid", ZoneNames::TABLE);
    Server_Card *oppBear = place(players[1], "Test Gold", ZoneNames::TABLE);
    ASSERT_TRUE(defiler && rock && oppBear);
    const int id = defiler->counterIdForType(QStringLiteral("+1/+1"));
    auto counters = [&](Server_Card *card) { return card->getCounter(id); };

    auto resolveOffer = [&](Server_Player *player) {
        const QList<Server_Card *> mine = offers(player);
        EXPECT_EQ(mine.size(), 1);
        if (mine.isEmpty()) {
            return;
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(mine[0]->getId());
        GameEventStorage ges;
        resolveFromUnder(player, cmd.card_id(), ges);
        ASSERT_EQ(player->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    };

    // A green creature spell: Defiler and the other creature get a counter; the spell on the stack does not.
    ASSERT_EQ(cast(players[0], "Test Bear"), Response::RespOk);
    Server_Card *bear = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->getName() == "Test Bear") {
            bear = card;
        }
    }
    ASSERT_NE(bear, nullptr);
    resolveOffer(players[0]);
    EXPECT_EQ(counters(defiler), 1);
    EXPECT_EQ(counters(rock), 1);
    EXPECT_EQ(counters(bear), 0) << "still on the stack";
    EXPECT_EQ(counters(oppBear), 0) << "only creatures you control";

    // Undo removes the counters.
    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(counters(defiler), 0);
    EXPECT_EQ(counters(rock), 0);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the offer is back";

    // Declining (moving the offer off) leaves the board alone; a green enchantment also triggers.
    ASSERT_EQ(cast(players[0], "Fungal Plots"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 2);
}

TEST_F(SpellCastTriggersTest, GreenPermanentCastWatcherIgnoresInstantsNonGreenAndOpponents)
{
    startGame();
    if (!haveDefiler) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    place(players[0], "Defiler of Vigor", ZoneNames::TABLE);
    ASSERT_EQ(cast(players[0], "Test Growth"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "green instant is not a permanent spell";
    ASSERT_EQ(cast(players[0], "Test Devoid"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "colourless creature";
    ASSERT_EQ(cast(players[1], "Test Bear"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "an opponent's green spell";
    ASSERT_EQ(cast(players[0], "Fungal Plots"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "green enchantment";
}

// KW-DEVOID (CR 702.114): K:Devoid makes the card colourless in every zone, so its mana cost's red does not count.
TEST_F(SpellCastTriggersTest, DevoidKeywordMakesRealCardColourless)
{
    startGame();
    if (!haveTyrant) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    place(players[0], "Test Red Watcher", ZoneNames::TABLE);
    place(players[1], "Test Colorless Watcher", ZoneNames::TABLE);
    Server_Card *tyrant = place(players[2], "Barrage Tyrant", ZoneNames::TABLE);
    ASSERT_NE(tyrant, nullptr);

    const rules::CardFacts facts = serverrules::factsOf(server.library, tyrant, true);
    EXPECT_TRUE(facts.colorsKnown);
    EXPECT_TRUE(facts.colors.isEmpty());
    EXPECT_EQ(rules::ValidSelector::parse("Creature.Colorless").matches(facts), rules::Match::Yes);
    EXPECT_EQ(rules::ValidSelector::parse("Creature.Red").matches(facts), rules::Match::No);
    EXPECT_EQ(rules::ValidSelector::parse("Creature.nonRed").matches(facts), rules::Match::Yes);
    const rules::SpellFacts spell = serverrules::spellFactsOf(server.library, tyrant, true);
    EXPECT_TRUE(spell.colorsKnown);
    EXPECT_TRUE(spell.colors.isEmpty());

    ASSERT_EQ(cast(players[1], "Barrage Tyrant"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "not red";
    EXPECT_EQ(offers(players[1]).size(), 1) << "colourless";
}

TEST(DevoidKeyword, FindsTheKeywordLine)
{
    EXPECT_TRUE(rules::keywordsHaveDevoid({"Flying", "Devoid"}));
    EXPECT_FALSE(rules::keywordsHaveDevoid({"Flying", "Protection:Card.Red"}));
}

// The front face's own "when you cast this spell" trigger is not offered for the Adventure half, and is for the
// creature half cast from exile afterwards.
TEST_F(SpellCastTriggersTest, AdventureHalfDoesNotOfferTheFrontFacesSelfTrigger)
{
    startGame();
    Server_Card *knight = place(players[0], "Test Questing Knight", ZoneNames::HAND);
    ASSERT_NE(knight, nullptr);
    ASSERT_EQ(moveCmd(players[0], knight, ZoneNames::HAND, ZoneNames::STACK, -1, "Test Quest"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the active face is the Adventure half";

    Command_ResolveCard resolve;
    resolve.set_card_id(knight->getId());
    GameEventStorage ges;
    resolveFromUnder(players[0], resolve.card_id(), ges);
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    Server_Card *exiled = zone(players[0], ZoneNames::EXILE)->getCards().first();
    ASSERT_EQ(moveCmd(players[0], exiled, ZoneNames::EXILE, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the creature half's own cast trigger";
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Questing Knight");
}

// SpellCastOrCopy listens for a copied spell too; a plain SpellCast watcher does not.
TEST_F(SpellCastTriggersTest, SpellCastOrCopyMatchesACopiedSpell)
{
    startGame();
    place(players[0], "Test Cast Or Copy Watcher", ZoneNames::TABLE);
    place(players[0], "Test Spell Copy Watcher", ZoneNames::TABLE);
    place(players[0], "Test Any Watcher", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_NE(bolt, nullptr);
    ASSERT_EQ(moveCmd(players[0], bolt, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    Server_Card *copy = place(players[0], "Test Copy Spell", ZoneNames::HAND);
    ASSERT_NE(copy, nullptr);
    ASSERT_EQ(moveCmd(players[0], copy, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);

    // Point the copy spell at the bolt.
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(copy->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::STACK);
    arrow.set_target_card_id(bolt->getId());
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);

    int castWatchers = 0;
    int castOrCopyWatchers = 0;
    for (Server_Card *offer : offers(players[0])) {
        castWatchers += offer->getName() == QLatin1String("Test Any Watcher") ? 1 : 0;
        castOrCopyWatchers += offer->getName() == QLatin1String("Test Cast Or Copy Watcher") ? 1 : 0;
    }
    ASSERT_EQ(castWatchers, 2) << "the bolt and the copy spell were cast";
    ASSERT_EQ(castOrCopyWatchers, 2);

    ASSERT_EQ(resolveCmd(players[0], copy), Response::RespOk);
    int bolts = 0;
    int copyWatchers = 0;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        bolts += c->getName() == QLatin1String("Test Bolt") ? 1 : 0;
        copyWatchers += c->getName() == QLatin1String("Test Spell Copy Watcher") ? 1 : 0;
    }
    ASSERT_EQ(bolts, 2) << "the copy was made";
    EXPECT_EQ(copyWatchers, 1) << "the SpellCopy watcher saw it";
    castWatchers = 0;
    castOrCopyWatchers = 0;
    for (Server_Card *offer : offers(players[0])) {
        castWatchers += offer->getName() == QLatin1String("Test Any Watcher") ? 1 : 0;
        castOrCopyWatchers += offer->getName() == QLatin1String("Test Cast Or Copy Watcher") ? 1 : 0;
    }
    EXPECT_EQ(castWatchers, 2) << "a copy is not cast";
    EXPECT_EQ(castOrCopyWatchers, 3) << "SpellCastOrCopy sees the copied spell";
}

// ---- MANA-SPENT-TRIGGER (t8-1001): mana tagged with `TriggersWhenSpent$` raises its SpellCast line when spent ----

TEST_F(SpellCastTriggersTest, SpentManaOfAMana6SpellOffersTheDrawTriggerAboveTheSpellAndDrawsACard)
{
    startGame();
    game->setActivePhase(3); // first main phase: sorcery-speed spells may be cast
    Server_Card *source = place(players[0], "Test Spent Draw", ZoneNames::TABLE);
    ASSERT_NE(source, nullptr);
    Server_Card *spell = castAndPay("Test Big Spell", source, 5);
    ASSERT_NE(spell, nullptr);
    ASSERT_TRUE(source->getTapped());
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1) << "one trigger for the one mana spent";
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    EXPECT_GT(stack.indexOf(mine[0]), stack.indexOf(spell)) << "above the spell";
    EXPECT_EQ(mine[0]->getName(), "Test Spent Draw");
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

TEST_F(SpellCastTriggersTest, SpentManaOfAMana5SpellOffersNothing)
{
    startGame();
    game->setActivePhase(3); // first main phase: sorcery-speed spells may be cast
    Server_Card *source = place(players[0], "Test Spent Draw", ZoneNames::TABLE);
    ASSERT_NE(castAndPay("Test Mid Spell", source, 4), nullptr);
    EXPECT_TRUE(source->getTapped());
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(SpellCastTriggersTest, SpentManaOfADragonSpellGainsLifeAndANonDragonOffersNothing)
{
    startGame();
    game->setActivePhase(3); // first main phase: sorcery-speed spells may be cast
    Server_Card *source = place(players[0], "Test Spent Life", ZoneNames::TABLE);
    ASSERT_NE(castAndPay("Test Dragon", source, 1), nullptr);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    const int lifeBefore = players[0]->getLifeTotal();
    ASSERT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore + 2);
}

TEST_F(SpellCastTriggersTest, SpentManaOfANonDragonSpellOffersNothing)
{
    startGame();
    game->setActivePhase(3); // first main phase: sorcery-speed spells may be cast
    Server_Card *source = place(players[0], "Test Spent Life", ZoneNames::TABLE);
    ASSERT_NE(castAndPay("Test Bear", source, 1), nullptr);
    EXPECT_TRUE(source->getTapped());
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a Bear is not a Dragon";
}

TEST_F(SpellCastTriggersTest, SpentManaOfADragonSpellOffersTheScryTrigger)
{
    startGame();
    game->setActivePhase(3); // first main phase: sorcery-speed spells may be cast
    Server_Card *source = place(players[0], "Test Spent Scry", ZoneNames::TABLE);
    ASSERT_NE(castAndPay("Test Dragon", source, 1), nullptr);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(SpellCastTriggersTest, TwoTaggedSourcesOfOneSpellOfferTwoTriggers)
{
    startGame();
    game->setActivePhase(3); // first main phase: sorcery-speed spells may be cast
    Server_Card *first = place(players[0], "Test Spent Life", ZoneNames::TABLE);
    Server_Card *second = place(players[0], "Test Spent Scry", ZoneNames::TABLE);
    first->setSummoningSick(false);
    second->setSummoningSick(false);
    ASSERT_EQ(cast(players[0], "Test Dragon"), Response::RespOk);
    Server_Card *spell = onStack(players[0], "Test Dragon");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(payWith(players[0], spell, {first, second}), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 2);
}

TEST_F(SpellCastTriggersTest, ManaSpentByHandOnACastSpellOffersNothing)
{
    startGame();
    game->setActivePhase(3); // first main phase: sorcery-speed spells may be cast
    place(players[0], "Test Spent Draw", ZoneNames::TABLE);
    ASSERT_EQ(cast(players[0], "Test Big Spell"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(SpellCastTriggersTest, SpentManaTappedBeforeThePaymentOffersItsTriggerAndUndoWithdrawsIt)
{
    startGame();
    game->setActivePhase(3);
    Server_Player *me = players[0];
    Server_Card *source = place(me, "Test Spent Draw", ZoneNames::TABLE);
    ASSERT_NE(source, nullptr);
    source->setSummoningSick(false);
    // Float Gilanra-like mana first, then cast and pay with the rest of the cost tapped for the payment.
    ASSERT_EQ(tapForMana(me, source), Response::RespOk);
    ASSERT_TRUE(source->getTapped());
    ASSERT_EQ(cast(me, "Test Big Spell"), Response::RespOk);
    Server_Card *spell = onStack(me, "Test Big Spell");
    ASSERT_NE(spell, nullptr);
    QList<Server_Card *> forests;
    for (int i = 0; i < 5; ++i) {
        forests.append(place(me, "Forest", ZoneNames::TABLE));
    }
    ASSERT_EQ(payWith(me, spell, forests), Response::RespOk);

    const rules::SpentProvenance &from = spell->getSpentFrom();
    ASSERT_TRUE(from.known);
    bool tagged = false;
    for (const auto &src : from.sources) {
        if (src.id == source->getId() && src.spentSvar == QLatin1String("TrigSpent")) {
            tagged = true;
            EXPECT_EQ(src.low, 1);
            EXPECT_EQ(src.high, 1);
        }
    }
    EXPECT_TRUE(tagged) << "the floating tagged mana is known to have been spent";
    const QList<Server_Card *> mine = offers(me);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Spent Draw");

    ASSERT_EQ(undoMana(me), Response::RespOk);
    EXPECT_TRUE(offers(me).isEmpty()) << "undoing the payment withdraws the trigger it raised";
    EXPECT_FALSE(spell->getSpentFrom().known);
    ASSERT_EQ(me->restrictedMana().provenance().size(), 1) << "the floating mana goes back to the ledger";
    EXPECT_EQ(me->restrictedMana().provenance().first().spentSvar, QStringLiteral("TrigSpent"));
}

TEST_F(SpellCastTriggersTest, SpentManaTapFirstThenPayEntirelyFromThePoolOffersItsTrigger)
{
    startGame();
    game->setActivePhase(3);
    Server_Player *me = players[0];
    Server_Card *source = place(me, "Test Spent Draw", ZoneNames::TABLE);
    ASSERT_NE(source, nullptr);
    source->setSummoningSick(false);
    ASSERT_EQ(tapForMana(me, source), Response::RespOk);
    QList<Server_Card *> forests;
    for (int i = 0; i < 5; ++i) {
        forests.append(place(me, "Forest", ZoneNames::TABLE));
        ASSERT_EQ(tapForMana(me, forests.last()), Response::RespOk);
    }
    ASSERT_EQ(cast(me, "Test Big Spell"), Response::RespOk);
    Server_Card *spell = onStack(me, "Test Big Spell");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(payWith(me, spell, {}), Response::RespOk) << "pay the whole cost from the pool";

    const rules::SpentProvenance &from = spell->getSpentFrom();
    ASSERT_TRUE(from.known);
    bool tagged = false;
    for (const auto &src : from.sources) {
        if (src.id == source->getId() && src.spentSvar == QLatin1String("TrigSpent")) {
            tagged = true;
            EXPECT_EQ(src.low, 1);
            EXPECT_EQ(src.high, 1);
        }
    }
    EXPECT_TRUE(tagged);
    const QList<Server_Card *> mine = offers(me);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Spent Draw");

    ASSERT_EQ(undoMana(me), Response::RespOk);
    EXPECT_TRUE(offers(me).isEmpty());
    EXPECT_FALSE(spell->getSpentFrom().known);
    bool restored = false;
    for (const rules::ProvenanceLot &lot : me->restrictedMana().provenance()) {
        if (lot.sourceId == source->getId() && lot.spentSvar == QLatin1String("TrigSpent")) {
            restored = true;
        }
    }
    EXPECT_TRUE(restored) << "undo puts all the floating mana, with its spent trigger, back in the ledger";
}

TEST_F(SpellCastTriggersTest, MixedFloatingPoolLogsANoticeNamingTheSourceAndOffersNothing)
{
    startGame();
    game->setActivePhase(3);
    Server_Player *me = players[0];
    Server_Card *source = place(me, "Test Spent Life", ZoneNames::TABLE);
    ASSERT_NE(source, nullptr);
    source->setSummoningSick(false);
    ASSERT_EQ(tapForMana(me, source), Response::RespOk);
    for (int i = 0; i < 2; ++i) {
        Server_Card *forest = place(me, "Forest", ZoneNames::TABLE);
        ASSERT_NE(forest, nullptr);
        ASSERT_EQ(tapForMana(me, forest), Response::RespOk);
    }
    ASSERT_EQ(cast(me, "Test Dragon"), Response::RespOk);
    Server_Card *spell = onStack(me, "Test Dragon");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(payWith(me, spell, {}), Response::RespOk) << "spend 2 of the 3 floating green mana";

    const rules::SpentProvenance &from = spell->getSpentFrom();
    ASSERT_TRUE(from.known);
    bool uncertain = false;
    for (const auto &src : from.sources) {
        if (src.id == source->getId() && src.spentSvar == QLatin1String("TrigSpent")) {
            uncertain = true;
            EXPECT_EQ(src.low, 0);
            EXPECT_EQ(src.high, 1);
        }
    }
    EXPECT_TRUE(uncertain);
    EXPECT_TRUE(offers(me).isEmpty()) << "a mixed pool that can't tell which mana went offers nothing";

    bool named = false;
    for (const Event_GameLogNotice &notice : uis[0]->noticeEvents) {
        if (notice.notice_type() != Event_GameLogNotice::RESOLVE_REFUSED) {
            continue;
        }
        if (QString::fromStdString(notice.card_name()) == QLatin1String("Test Spent Life")) {
            named = true;
            EXPECT_NE(QString::fromStdString(notice.reason()).indexOf(QStringLiteral("Test Spent Life")), -1)
                << "the notice names the source and says its trigger may have been missed";
        }
    }
    EXPECT_TRUE(named) << "a notice names the source whose spent-mana trigger may have been missed";
}

TEST_F(SpellCastTriggersTest, FloatingTaggedManaLeftUnspentOffersNothing)
{
    startGame();
    game->setActivePhase(3);
    Server_Player *me = players[0];
    Server_Card *source = place(me, "Test Spent Draw", ZoneNames::TABLE);
    ASSERT_NE(source, nullptr);
    source->setSummoningSick(false);
    // The tagged mana floats while six tapped Forests pay for the spell exactly.
    ASSERT_EQ(tapForMana(me, source), Response::RespOk);
    ASSERT_EQ(cast(me, "Test Big Spell"), Response::RespOk);
    Server_Card *spell = onStack(me, "Test Big Spell");
    ASSERT_NE(spell, nullptr);
    QList<Server_Card *> forests;
    for (int i = 0; i < 6; ++i) {
        forests.append(place(me, "Forest", ZoneNames::TABLE));
    }
    ASSERT_EQ(payWith(me, spell, forests), Response::RespOk);
    EXPECT_TRUE(offers(me).isEmpty());
    ASSERT_EQ(me->restrictedMana().provenance().size(), 1);
    EXPECT_EQ(me->restrictedMana().provenance().first().spentSvar, QStringLiteral("TrigSpent"));
}

TEST(SpentTriggerCoverage, TheRunnableSpellCastShapesAreSupportedAndAnUnrunnableOneStaysRefused)
{
    const auto reasons = [](const char *trigger, const char *body) {
        const QString text =
            QStringLiteral("Name:T\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ G | TriggersWhenSpent$ "
                           "TrigSpent\nSVar:TrigSpent:%1\nSVar:TrigBody:%2\n")
                .arg(QString::fromLatin1(trigger), QString::fromLatin1(body));
        const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        QStringList out = support.vetoReasons;
        for (const rules::AbilitySupport &a : support.abilities) {
            out << a.reasons;
        }
        return out;
    };
    EXPECT_FALSE(reasons("Mode$ SpellCast | ValidCard$ Creature.Dragon | ValidActivatingPlayer$ You | Execute$ "
                         "TrigBody",
                         "DB$ Scry | ScryNum$ 2")
                     .contains(QStringLiteral("param:Mana.TriggersWhenSpent")));
    EXPECT_TRUE(reasons("Mode$ SpellCast | ValidCard$ Creature.Dragon | ValidActivatingPlayer$ You | Execute$ "
                        "TrigBody",
                        "DB$ Animate | Defined$ TriggeredCard | Power$ 4")
                    .contains(QStringLiteral("param:Mana.TriggersWhenSpent")));
    EXPECT_TRUE(reasons("Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ Opponent | Execute$ TrigBody",
                        "DB$ Draw")
                    .contains(QStringLiteral("param:Mana.TriggersWhenSpent")));
}

// ---- t8-1005: a SpellAbilityCast spent-mana line (Sunken Palace) also fires for an activated ability ----

TEST_F(SpellCastTriggersTest, SpentManaOfAPalaceOnAnInstantOffersACopyTriggerAndResolvingCopiesIt)
{
    startGame();
    Server_Card *palace = place(players[0], "Test Palace", ZoneNames::TABLE);
    ASSERT_NE(palace, nullptr);
    Server_Card *spell = castAndPay("Test Bolt", palace, 0);
    ASSERT_NE(spell, nullptr);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Palace");
    ASSERT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
    int copies = 0;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        copies += card->getName() == "Test Bolt" ? 1 : 0;
    }
    EXPECT_EQ(copies, 2) << "the spell and its copy";
}

TEST_F(SpellCastTriggersTest, SpentManaOfAPalaceOnAnActivatedAbilityOffersACopyOfTheAbility)
{
    startGame();
    Server_Card *palace = place(players[0], "Test Palace", ZoneNames::TABLE);
    Server_Card *pinger = place(players[0], "Test Pinger", ZoneNames::TABLE);
    ASSERT_NE(palace, nullptr);
    ASSERT_NE(pinger, nullptr);
    ASSERT_EQ(activateCmd(players[0], pinger, 0), Response::RespOk);
    const QList<Server_Card *> abilities = abilitiesOnStack(players[0], "Test Pinger");
    ASSERT_EQ(abilities.size(), 1);
    ASSERT_TRUE(offers(players[0]).isEmpty()) << "nothing is spent before the cost is paid";
    ASSERT_EQ(payWith(players[0], abilities[0], {palace}), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Palace");
    ASSERT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
    const QList<Server_Card *> after = abilitiesOnStack(players[0], "Test Pinger");
    EXPECT_EQ(after.size(), 2) << "the ability and its copy";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a copy is not activated, so nothing retriggers";
}

TEST_F(SpellCastTriggersTest, SpentManaOfAPalaceOnAManaAbilityOffersNothing)
{
    startGame();
    Server_Card *palace = place(players[0], "Test Palace", ZoneNames::TABLE);
    Server_Card *filter = place(players[0], "Test Filter", ZoneNames::TABLE);
    ASSERT_NE(palace, nullptr);
    ASSERT_NE(filter, nullptr);
    // Palace mana goes into the pool, then is spent paying the cost of a mana ability (CR 605.3b: never a stack
    // object).
    const auto tapForMana = [&](Server_Card *card) {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        GameEventStorage ges;
        resolveFromUnder(players[0], command, ges);
        const Response::ResponseCode response = players[0]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    };
    ASSERT_EQ(tapForMana(palace), Response::RespOk);
    ASSERT_TRUE(palace->getTapped());
    ASSERT_EQ(tapForMana(filter), Response::RespOk) << "the Filter's {1} cost is paid with the Palace's mana";
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(card->isOfferedAbility())
            << "a mana ability left a stack object: " << card->getName().toStdString();
    }
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "mana spent on a mana ability raises no Palace copy trigger";
}

TEST_F(SpellCastTriggersTest, TakingBackThePaymentOfAnAbilityTakesBackThePalaceTrigger)
{
    startGame();
    Server_Card *palace = place(players[0], "Test Palace", ZoneNames::TABLE);
    Server_Card *pinger = place(players[0], "Test Pinger", ZoneNames::TABLE);
    ASSERT_EQ(activateCmd(players[0], pinger, 0), Response::RespOk);
    Server_Card *ability = abilitiesOnStack(players[0], "Test Pinger").value(0);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(payWith(players[0], ability, {palace}), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_TRUE(palace->getTapped());
    Command_UndoMana undo;
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoMana(undo, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_FALSE(palace->getTapped()) << "the payment is taken back";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "and so is the trigger its mana raised";
    ASSERT_EQ(abilitiesOnStack(players[0], "Test Pinger").size(), 1);
    // Paying again offers it again: nothing was left half undone.
    ASSERT_EQ(payWith(players[0], abilitiesOnStack(players[0], "Test Pinger")[0], {palace}), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST(SpentTriggerCoverage, ASpellAbilityCastLineIsSupportedOnlyForSpellsAndActivatedAbilities)
{
    const auto reasons = [](const char *trigger) {
        const QString text =
            QStringLiteral("Name:T\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ U | TriggersWhenSpent$ "
                           "TrigSpent\nSVar:TrigSpent:%1\nSVar:TrigBody:DB$ CopySpellAbility | Defined$ "
                           "TriggeredSpellAbility | MayChooseTarget$ True\n")
                .arg(QString::fromLatin1(trigger));
        const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        QStringList out = support.vetoReasons;
        for (const rules::AbilitySupport &a : support.abilities) {
            out << a.reasons;
        }
        return out;
    };
    EXPECT_FALSE(reasons("Mode$ SpellAbilityCast | ValidSA$ Spell,Activated | ValidActivatingPlayer$ You | Execute$ "
                         "TrigBody")
                     .contains(QStringLiteral("param:Mana.TriggersWhenSpent")));
    EXPECT_TRUE(reasons("Mode$ SpellAbilityCast | ValidSA$ Activated.Loyalty | ValidActivatingPlayer$ You | Execute$ "
                        "TrigBody")
                    .contains(QStringLiteral("param:Mana.TriggersWhenSpent")));
    EXPECT_TRUE(reasons("Mode$ SpellAbilityCast | ValidSA$ Spell,Activated | ValidActivatingPlayer$ Opponent | "
                        "Execute$ TrigBody")
                    .contains(QStringLiteral("param:Mana.TriggersWhenSpent")));
}

TEST(SpentTriggerCoverage, SunkenPalaceNoLongerReportsTheSpentTriggerTag)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + "/s/sunken_palace.txt");
    if (folder.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "no Forge cardsfolder";
    }
    const rules::FaceSupport support =
        rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(file.readAll())).faces[0]);
    QStringList out = support.vetoReasons;
    for (const rules::AbilitySupport &a : support.abilities) {
        out << a.reasons;
    }
    EXPECT_FALSE(out.contains(QStringLiteral("param:Mana.TriggersWhenSpent")));
}

// ---- t8-1004: the spent-mana trigger's Animate and Token bodies ----

TEST_F(SpellCastTriggersTest, SpentManaOnACreatureSpellAnimatesItToABase4By3)
{
    startGame();
    game->setActivePhase(3); // first main phase
    Server_Card *source = place(players[0], "Test Spent Animate", ZoneNames::TABLE);
    ASSERT_NE(source, nullptr);
    Server_Card *spell = castAndPay("Test Bear", source, 1);
    ASSERT_NE(spell, nullptr);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    ASSERT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    Server_Card *bear = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Test Bear")) {
            bear = card;
        }
    }
    ASSERT_NE(bear, nullptr) << "the spell resolved onto the battlefield";
    EXPECT_EQ(bear->getPT(), "4/3");
}

TEST_F(SpellCastTriggersTest, SpentManaOnANoncreatureSpellOffersNoAnimate)
{
    startGame();
    game->setActivePhase(3);
    Server_Card *source = place(players[0], "Test Spent Animate", ZoneNames::TABLE);
    ASSERT_NE(castAndPay("Test Rock", source, 1), nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(SpellCastTriggersTest, SpentManaOnAnAuraSpellCreatesAGremlinAndANonAuraOffersNothing)
{
    startGame();
    game->setActivePhase(3);
    Server_Card *source = place(players[0], "Test Spent Token", ZoneNames::TABLE);
    ASSERT_NE(castAndPay("Test Aura Spell", source, 1), nullptr);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    ASSERT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
    int gremlins = 0;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Gremlin Token")) {
            ++gremlins;
            EXPECT_EQ(card->getPT(), "1/1");
        }
    }
    EXPECT_EQ(gremlins, 1);
}

TEST_F(SpellCastTriggersTest, SpentManaOnANonAuraSpellOffersNoGremlin)
{
    startGame();
    game->setActivePhase(3);
    Server_Card *source = place(players[0], "Test Spent Token", ZoneNames::TABLE);
    ASSERT_NE(castAndPay("Test Bear", source, 1), nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a Bear is not an Aura";
}

TEST(SpentTriggerCoverage, AnimateAndTokenBodiesAreRunnableOnlyInTheirNarrowShapes)
{
    const auto vetoed = [](const char *trigger, const char *body) {
        const QString text =
            QStringLiteral("Name:T\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ G | TriggersWhenSpent$ "
                           "TrigSpent\nSVar:TrigSpent:%1\nSVar:TrigBody:%2\n")
                .arg(QString::fromLatin1(trigger), QString::fromLatin1(body));
        const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        QStringList out = support.vetoReasons;
        for (const rules::AbilitySupport &a : support.abilities) {
            out << a.reasons;
        }
        return out.contains(QStringLiteral("param:Mana.TriggersWhenSpent"));
    };
    const char *creature = "Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ You | Execute$ TrigBody";
    EXPECT_FALSE(
        vetoed(creature, "DB$ Animate | Defined$ TriggeredCard | Duration$ Permanent | Power$ 4 | Toughness$ 3"));
    EXPECT_TRUE(vetoed(creature, "DB$ Animate | Defined$ TriggeredCard | Power$ 4 | Toughness$ 3"));
    EXPECT_TRUE(vetoed(creature, "DB$ Animate | Defined$ Self | Duration$ Permanent | Power$ 4 | Toughness$ 3"));
    EXPECT_FALSE(vetoed("Mode$ SpellCast | ValidCard$ Aura | Execute$ TrigBody",
                        "DB$ Token | TokenScript$ r_1_1_gremlin | TokenOwner$ You"));
    EXPECT_TRUE(vetoed("Mode$ SpellCast | ValidCard$ Aura | Execute$ TrigBody",
                       "DB$ Token | TokenScript$ r_1_1_gremlin | TokenOwner$ Opponent"));
}
