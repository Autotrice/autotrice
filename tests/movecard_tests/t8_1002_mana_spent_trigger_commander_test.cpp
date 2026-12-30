/** @file t8_1002_mana_spent_trigger_commander_test.cpp
 *  @brief Spent-mana triggers that read the caster's commander (Path of Ancestry, Study Hall; t8-1002).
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
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
    // MANA-SPENT-COMMANDER (t8-1002): the commander-reading shapes of Path of Ancestry and Study Hall.
    {"cmdr", "Name:Test Elf Commander\nManaCost:1 G\nTypes:Legendary Creature Elf Warrior\nPT:2/2\n"},
    {"cmdr2", "Name:Test Elf Partner\nManaCost:1 G\nTypes:Legendary Creature Elf Cleric\nPT:2/2\n"},
    {"elfscout", "Name:Test Elf Scout\nManaCost:1 G\nTypes:Creature Elf Scout\nPT:1/1\n"},
    {"ancestry", "Name:Test Ancestry Land\nTypes:Land\n"
                 "A:AB$ Mana | Cost$ T | Produced$ G | TriggersWhenSpent$ TrigScry\n"
                 "SVar:TrigScry:Mode$ SpellCast | ValidCard$ Creature.sharesCreatureTypeWith Commander | "
                 "Execute$ DBScry\nSVar:DBScry:DB$ Scry | ScryNum$ 1\n"},
    {"studyhall", "Name:Test Study Land\nTypes:Land\n"
                  "A:AB$ Mana | Cost$ T | Produced$ G | TriggersWhenSpent$ TrigSpent\n"
                  "SVar:TrigSpent:Mode$ SpellCast | ValidCard$ Card.IsCommander+YouOwn | ValidActivatingPlayer$ You | "
                  "Execute$ TrigScry\nSVar:TrigScry:DB$ Scry | ScryNum$ X\n"
                  "SVar:X:TriggeredCard$CommanderCastFromCommandZone\n"},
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
                             "Test Big Spell",
                             "Test Mid Spell",
                             "Test Elf Commander",
                             "Test Elf Partner",
                             "Test Elf Scout",
                             "Test Ancestry Land",
                             "Test Study Land",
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
    bool commanderRules = false;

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
                          .commanderRules = commanderRules,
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
                                   const QString &activeFace = {},
                                   bool cast = false)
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
        if (cast) {
            cmd->set_intent(Command_MoveCard::INTENT_CAST);
        }
        GameEventStorage ges;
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
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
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
        QList<Server_Card *> sources{source};
        for (int i = 0; i < forests; ++i) {
            sources.append(place(players[0], "Forest", ZoneNames::TABLE));
        }
        EXPECT_EQ(payWith(players[0], spell, sources), Response::RespOk) << "pay";
        return spell;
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
};

} // namespace

class SpentCommanderTest : public SpellCastTriggersTest
{
protected:
    void SetUp() override
    {
        commanderRules = true;
        SpellCastTriggersTest::SetUp();
    }

    /// Registers a hand copy of the commander and parks it in the command zone.
    Server_Card *commanderInCommandZone()
    {
        Server_Card *card = place(players[0], "Test Elf Commander", ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        GameEventStorage reg;
        players[0]->registerCommander(card, &reg, false);
        EXPECT_EQ(moveCmd(players[0], card, ZoneNames::HAND, ZoneNames::COMMAND), Response::RespOk);
        for (Server_Card *c : zone(players[0], ZoneNames::COMMAND)->getCards()) {
            if (c->getName() == QLatin1String("Test Elf Commander")) {
                return c;
            }
        }
        return nullptr;
    }

    /// Casts the commander from the command zone and pays it with @p source and @p forests Forests (its {1}{G}
    /// plus {2} of tax for each earlier cast).
    Server_Card *castCommander(Server_Card *commander, Server_Card *source, int forests)
    {
        EXPECT_EQ(moveCmd(players[0], commander, ZoneNames::COMMAND, ZoneNames::STACK, -1, {}, true), Response::RespOk);
        Server_Card *spell = onStack(players[0], "Test Elf Commander");
        if (!spell) {
            ADD_FAILURE() << "commander not cast";
            return nullptr;
        }
        QList<Server_Card *> sources{source};
        for (int i = 0; i < forests; ++i) {
            sources.append(place(players[0], "Forest", ZoneNames::TABLE));
        }
        EXPECT_EQ(payWith(players[0], spell, sources), Response::RespOk);
        return spell;
    }

    /// Resolves @p offer and returns how many cards the scry prompt shows.
    int scryOptions(Server_Card *offer)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        int options = -1;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                options = event.GetExtension(Event_PromptRequest::ext).prompt().options_size();
            }
        }
        ges.sendToGame(game);
        return options;
    }
};

TEST_F(SpentCommanderTest, PathOfAncestryScriesOnACreatureSharingATypeWithTheCommander)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(commanderInCommandZone(), nullptr);
    Server_Card *source = place(players[0], "Test Ancestry Land", ZoneNames::TABLE);
    ASSERT_NE(castAndPay("Test Elf Scout", source, 1), nullptr);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1) << "the Elf shares a creature type with the Elf commander";
    EXPECT_EQ(scryOptions(mine[0]), 1);
}

TEST_F(SpentCommanderTest, PathOfAncestryOffersNothingForANonSharingCreature)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(commanderInCommandZone(), nullptr);
    Server_Card *source = place(players[0], "Test Ancestry Land", ZoneNames::TABLE);
    ASSERT_NE(castAndPay("Test Dragon", source, 1), nullptr);
    EXPECT_TRUE(source->getTapped());
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a Dragon shares nothing with an Elf";
}

TEST_F(SpentCommanderTest, PathOfAncestryOffersNothingForANoncreatureSpell)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(commanderInCommandZone(), nullptr);
    Server_Card *source = place(players[0], "Test Ancestry Land", ZoneNames::TABLE);
    ASSERT_NE(castAndPay("Test Growth", source, 0), nullptr);
    EXPECT_TRUE(source->getTapped());
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "an instant is not a creature spell";
}

TEST_F(SpentCommanderTest, StudyHallScriesForTheNumberOfCommanderCastsIncludingThisOne)
{
    startGame();
    game->setActivePhase(3);
    Server_Card *commander = commanderInCommandZone();
    ASSERT_NE(commander, nullptr);
    Server_Counter *tax = players[0]->getCounters().value(players[0]->getCommanderTaxCounterId(commander), nullptr);
    ASSERT_NE(tax, nullptr);
    GameCommand setTax; // one earlier cast
    auto *setCmd = setTax.MutableExtension(Command_SetCounter::ext);
    setCmd->set_counter_id(tax->getId());
    setCmd->set_value(Server_Player::COMMANDER_TAX_PER_CAST);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(setTax, rc, ges), Response::RespOk);
    ASSERT_EQ(tax->getCount(), Server_Player::COMMANDER_TAX_PER_CAST);
    Server_Card *source = place(players[0], "Test Study Land", ZoneNames::TABLE);
    ASSERT_NE(castCommander(commander, source, 3), nullptr);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(scryOptions(mine[0]), 2) << "the second cast from the command zone scries 2";
}

TEST_F(SpentCommanderTest, StudyHallOffersNothingForAnotherCard)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(commanderInCommandZone(), nullptr);
    Server_Card *source = place(players[0], "Test Study Land", ZoneNames::TABLE);
    ASSERT_NE(castAndPay("Test Elf Scout", source, 1), nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "only the commander counts";
}

TEST_F(SpentCommanderTest, StudyHallCountsOnlyTheCastCommanderNotItsPartner)
{
    startGame();
    game->setActivePhase(3);
    Server_Card *first = commanderInCommandZone();
    ASSERT_NE(first, nullptr);
    Server_Card *partnerHand = place(players[0], "Test Elf Partner", ZoneNames::HAND);
    ASSERT_NE(partnerHand, nullptr);
    GameEventStorage reg;
    players[0]->registerCommander(partnerHand, &reg, false);
    ASSERT_EQ(moveCmd(players[0], partnerHand, ZoneNames::HAND, ZoneNames::COMMAND), Response::RespOk);
    Server_Card *partner = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::COMMAND)->getCards()) {
        if (c->getName() == QLatin1String("Test Elf Partner")) {
            partner = c;
        }
    }
    ASSERT_NE(partner, nullptr);
    // The first commander has been cast three times before; the partner never.
    Server_Counter *tax = players[0]->getCounters().value(players[0]->getCommanderTaxCounterId(first), nullptr);
    ASSERT_NE(tax, nullptr);
    GameCommand setTax;
    auto *setCmd = setTax.MutableExtension(Command_SetCounter::ext);
    setCmd->set_counter_id(tax->getId());
    setCmd->set_value(3 * Server_Player::COMMANDER_TAX_PER_CAST);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(setTax, rc, ges), Response::RespOk);
    Server_Card *source = place(players[0], "Test Study Land", ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[0], partner, ZoneNames::COMMAND, ZoneNames::STACK, -1, {}, true), Response::RespOk);
    Server_Card *spell = onStack(players[0], "Test Elf Partner");
    ASSERT_NE(spell, nullptr);
    QList<Server_Card *> sources{source, place(players[0], "Forest", ZoneNames::TABLE)};
    ASSERT_EQ(payWith(players[0], spell, sources), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(scryOptions(mine[0]), 1) << "the partner's first cast scries 1, not the sum over both commanders";
}

TEST(SpentCommanderCoverage, TheRealPathOfAncestryAndStudyHallNoLongerReportTheSpentTag)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    for (const char *path : {"/p/path_of_ancestry.txt", "/s/study_hall.txt"}) {
        QFile file(folder + QLatin1String(path));
        if (folder.isEmpty() || !file.open(QIODevice::ReadOnly)) {
            GTEST_SKIP() << "no Forge card folder";
        }
        const rules::FaceSupport support =
            rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(file.readAll())).faces[0]);
        QStringList reasons = support.vetoReasons;
        for (const rules::AbilitySupport &a : support.abilities) {
            reasons << a.reasons;
        }
        EXPECT_FALSE(reasons.contains(QStringLiteral("param:Mana.TriggersWhenSpent"))) << path;
        EXPECT_TRUE(support.vetoReasons.isEmpty()) << path;
        for (const rules::AbilitySupport &a : support.abilities) {
            EXPECT_TRUE(a.reasons.isEmpty()) << path << ": " << a.reasons.join(QLatin1Char(',')).toStdString();
        }
    }
}
