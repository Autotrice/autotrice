/** @file undo_fidelity_test.cpp
 *  @brief UNDO-FIDELITY: undo puts a card back as it was: a resolved spell's targeting arrows, an offered trigger's
 * card id, battlefield cardSlots after combat damage. Forge-syntax scripts: need FORGE_CARDSFOLDER.
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/game_state_snapshot.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/undo_entries.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_arrow.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            sent.append(event);
        }
    }
    QList<GameEvent> sent;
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

/// The real script of @p file ("d/devoted_druid.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

// The real script when FORGE_CARDSFOLDER is set, else a minimal stand-in so every deck card has known types (a
// library search or a typed target needs them). Tests that rely on the real abilities still use NEED_FORGE().
const char *kRealScripts[][3] = {
    {"m/murder.txt", "murder",
     "Name:Test Instant Alpha\nManaCost:1 B B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"g/grizzly_bears.txt", "bears", "Name:Test Creature Bravo\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"e/elvish_visionary.txt", "visionary",
     "Name:Test Creature Charlie\nManaCost:1 G\nTypes:Creature Elf Shaman\nPT:1/1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Instant Alpha", "Test Creature Charlie", "Test Bolt", "Test Watcher", "Test Shuffle",
                             "Test Shuffle", "Test Search", "Test Tuck", "Test Search Vote", "Test Scry Flash"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Creature Bravo", "main");
    }
    for (const char *name : {"Dark Ritual", "Night's Whisper", "Switcheroo", "Banisher Priest", "Test Swamp",
                             "Test Coast", "Test Forest", "Test Vent", "Test Restricted"}) {
        for (int i = 0; i < 2; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class UndoFidelityTest : public ::testing::Test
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
        for (const auto &[file, name, fallback] : kRealScripts) {
            QString text = realScript(file);
            const QString stand_in = QString::fromUtf8(fallback);
            // The cards carry invented names; a real script keeps its abilities but takes the stand-in's Name line.
            if (text.isEmpty()) {
                text = stand_in;
            } else {
                text.replace(QRegularExpression("^Name:[^\n]*"), stand_in.left(stand_in.indexOf('\n')));
            }
            server.library.addScript(name, text);
        }
        for (const auto &[path, file] :
             QList<QPair<const char *, const char *>>{{"dark_ritual", "d/dark_ritual.txt"},
                                                      {"nights_whisper", "n/nights_whisper.txt"},
                                                      {"switcheroo", "s/switcheroo.txt"},
                                                      {"banisher_priest", "b/banisher_priest.txt"}}) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(path, text);
            }
        }
        server.library.addScript("test_swamp", "Name:Test Swamp\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ B\n");
        server.library.addScript("test_forest", "Name:Test Forest\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G\n");
        server.library.addScript("test_coast",
                                 "Name:Test Coast\nTypes:Land\nA:AB$ Mana | Cost$ T PayLife<1> | Produced$ G\n");
        server.library.addScript("test_vent",
                                 "Name:Test Vent\nManaCost:R\nTypes:Instant\nA:SP$ Mana | Produced$ R | Amount$ 6 | "
                                 "PersistentMana$ True\n");
        server.library.addScript("test_restricted",
                                 "Name:Test Restricted\nManaCost:G\nTypes:Instant\nA:SP$ Mana | Produced$ G | "
                                 "RestrictValid$ Spell.Creature\n");
        server.library.addScript("bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 2\n");
        server.library.addScript("shuffle",
                                 "Name:Test Shuffle\nManaCost:U\nTypes:Sorcery\nA:SP$ Shuffle | Defined$ You\n");
        server.library.addScript("search",
                                 "Name:Test Search\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                                 "Destination$ Hand | ChangeType$ Creature | ChangeNum$ 1 | Shuffle$ True\n");
        // review-G6: a search, then a vote that waits for it (a late-expanded choice: the plan pauses at the vote and
        // the resume expands it).
        server.library.addScript("searchvote",
                                 "Name:Test Search Vote\nManaCost:1 B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ "
                                 "Library | Destination$ Hand | ChangeType$ Creature | ChangeNum$ 1 | Shuffle$ True | "
                                 "SubAbility$ DBVote\n"
                                 "SVar:DBVote:DB$ Vote | Defined$ Player | Choices$ DBUp,DBDown\n"
                                 "SVar:DBUp:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ Up\n"
                                 "SVar:DBDown:DB$ LoseLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Down\n");
        // review-G6-L4: a scry that pauses before a late unless (it prices the creature the first link put onto the
        // battlefield): the resume carries the late unless and asks it after the scry.
        server.library.addScript(
            "scryflash", "Name:Test Scry Flash\nManaCost:U\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | "
                         "Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ 1 | Hidden$ True | Mandatory$ "
                         "True | RememberChanged$ True | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBScry\n"
                         "SVar:DBScry:DB$ Scry | ScryNum$ 1 | SubAbility$ DBLife\n"
                         "SVar:DBLife:DB$ GainLife | LifeAmount$ 2 | UnlessCost$ DefinedCost_Remembered | "
                         "UnlessPayer$ You | SubAbility$ DBCleanup\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
        server.library.addScript(
            "tuck", "Name:Test Tuck\nManaCost:1 U\nTypes:Instant\nA:SP$ ChangeZone | ValidTgts$ Creature | Origin$ "
                    "Battlefield | Destination$ Library | Shuffle$ True\n");
        server.library.addScript(
            "watcher", "Name:Test Watcher\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                       "T:Mode$ SpellCast | ValidCard$ Instant | ValidActivatingPlayer$ You | TriggerZones$ "
                       "Battlefield | Execute$ TrigGain | TriggerDescription$ Whenever you cast an instant, gain 1.\n"
                       "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n");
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode resolveViaCommand(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return run(player, command);
    }

    static Response::ResponseCode undoViaCommand(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return run(player, command);
    }

    static Response::ResponseCode tap(Server_Player *player, Server_Card *land)
    {
        GameCommand command;
        auto *tapped = command.MutableExtension(Command_TapForMana::ext);
        tapped->set_card_id(land->getId());
        tapped->set_ability_index(0);
        return run(player, command);
    }

    static Response::ResponseCode undoMana(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return run(player, command);
    }

    static int manaCount(Server_Player *player, const char *name)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == QLatin1String(name)) {
                return counter->getCount();
            }
        }
        return -1;
    }

    static int stateChanges(const QuietUserInterface *ui)
    {
        int n = 0;
        for (const GameEvent &event : ui->sent) {
            n += event.HasExtension(Event_GameStateChanged::ext) ? 1 : 0;
        }
        return n;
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
};

#define NEED_FORGE()                                                                                                   \
    if (realScript("m/murder.txt").isEmpty()) {                                                                        \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

Server_CardZone *zoneOf(Server_Player *player, const char *name)
{
    return player->getZones().value(name);
}

QList<Server_Card *> stackTokens(Server_Player *player)
{
    QList<Server_Card *> tokens;
    for (Server_Card *card : zoneOf(player, ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            tokens.append(card);
        }
    }
    return tokens;
}

QList<ServerInfo_Arrow> arrowInfos(Server_Player *player)
{
    QList<ServerInfo_Arrow> out;
    for (Server_Arrow *arrow : player->getArrows()) {
        ServerInfo_Arrow info;
        arrow->getInfo(&info);
        out.append(info);
    }
    return out;
}

QList<int> libraryIds(Server_Player *player)
{
    QList<int> ids;
    for (const Server_Card *card : zoneOf(player, ZoneNames::DECK)->getCards()) {
        ids.append(card->getId());
    }
    return ids;
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

TEST_F(UndoFidelityTest, UndoPutsAResolvedTargetedSpellBackWithItsArrowToACreatureAndAPlayer)
{
    NEED_FORGE();
    startGame();
    Server_Card *bears = put(players[1], "Test Creature Bravo", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Instant Alpha", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bears), Response::RespOk);
    const QList<ServerInfo_Arrow> before = arrowInfos(players[0]);
    ASSERT_EQ(before.size(), 1);
    const int spellId = spell->getId();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Creature Bravo"), 0);
    EXPECT_TRUE(players[0]->getArrows().isEmpty());

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Creature Bravo"), 1);
    ASSERT_EQ(zoneOf(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zoneOf(players[0], ZoneNames::STACK)->getCards().first()->getId(), spellId);
    const QList<ServerInfo_Arrow> after = arrowInfos(players[0]);
    ASSERT_EQ(after.size(), 1);
    EXPECT_EQ(after.first().ShortDebugString(), before.first().ShortDebugString());

    // The restored arrow is a real one: the spell resolves again from it.
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], zoneOf(players[0], ZoneNames::STACK)->getCards().first(), again), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Creature Bravo"), 0);
}

TEST_F(UndoFidelityTest, UndoGivesAResolvedOfferedTriggerItsOriginalCardId)
{
    NEED_FORGE();
    startGame();
    Server_Card *elf = put(players[0], "Test Creature Charlie", ZoneNames::HAND);
    GameCommand moveCommand;
    auto *mc = moveCommand.MutableExtension(Command_MoveCard::ext);
    mc->set_start_player_id(0);
    mc->set_start_zone(ZoneNames::HAND);
    mc->mutable_cards_to_move()->add_card()->set_card_id(elf->getId());
    mc->set_target_player_id(0);
    mc->set_target_zone(ZoneNames::TABLE);
    mc->set_x(0);
    mc->set_y(0);
    GameEventStorage cast;
    ResponseContainer moveRc(0);
    ASSERT_EQ(players[0]->processGameCommand(moveCommand, moveRc, cast),
              Response::RespOk); // its enters trigger is offered
    const QList<Server_Card *> offered = stackTokens(players[0]);
    ASSERT_EQ(offered.size(), 1);
    const int tokenId = offered.first()->getId();
    const int handBefore = zoneOf(players[0], ZoneNames::HAND)->getCards().size();

    GameEventStorage resolved;
    ASSERT_EQ(resolve(players[0], offered.first(), resolved), Response::RespOk);
    EXPECT_TRUE(stackTokens(players[0]).isEmpty());
    EXPECT_EQ(zoneOf(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zoneOf(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    const QList<Server_Card *> back = stackTokens(players[0]);
    ASSERT_EQ(back.size(), 1);
    EXPECT_EQ(back.first()->getId(), tokenId);
}

TEST_F(UndoFidelityTest, UndoOfCombatDamageGivesEveryCreatureItsSlotBack)
{
    NEED_FORGE();
    startGame();
    QList<Server_Card *> attackers;
    for (int i = 0; i < 3; ++i) {
        Server_Card *bear = put(players[0], "Test Creature Bravo", ZoneNames::TABLE);
        bear->setPT("2/2");
        attackers.append(bear);
    }
    QList<Server_Card *> blockers;
    for (int i = 0; i < 2; ++i) {
        Server_Card *bear = put(players[1], "Test Creature Bravo", ZoneNames::TABLE);
        bear->setPT("2/2");
        blockers.append(bear);
    }
    QMap<int, QPair<int, int>> cardSlots; // card id -> (x, y) on both battlefields
    for (Server_Player *p : players) {
        for (const Server_Card *c : zoneOf(p, ZoneNames::TABLE)->getCards()) {
            cardSlots.insert(p->getPlayerId() * 1000 + c->getId(), {c->getX(), c->getY()});
        }
    }
    // The first two attackers are blocked and trade; the third gets through.
    game->setActivePhase(5);
    for (Server_Card *a : attackers) {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(a->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
    }
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(cmd, rc, ges), Response::RespOk);
    }
    game->setActivePhase(6);
    for (int i = 0; i < 2; ++i) {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blockers[i]->getId());
        cmd.set_attacker_player_id(0);
        cmd.set_attacker_card_id(attackers[i]->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
    }
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdConfirmCombat(cmd, rc, ges), Response::RespOk);
    }
    {
        Command_DealCombatDamage cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(cmd, rc, ges), Response::RespOk);
    }
    EXPECT_EQ(zoneOf(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zoneOf(players[1], ZoneNames::TABLE)->getCards().size(), 0);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    for (Server_Player *p : players) {
        for (const Server_Card *c : zoneOf(p, ZoneNames::TABLE)->getCards()) {
            const auto it = cardSlots.constFind(p->getPlayerId() * 1000 + c->getId());
            ASSERT_NE(it, cardSlots.constEnd()) << "card " << c->getId() << " came back under a new id";
            EXPECT_EQ(qMakePair(c->getX(), c->getY()), it.value()) << "card " << c->getId();
        }
    }
    EXPECT_EQ(zoneOf(players[0], ZoneNames::TABLE)->getCards().size(), 3);
    EXPECT_EQ(zoneOf(players[1], ZoneNames::TABLE)->getCards().size(), 2);
}

TEST_F(UndoFidelityTest, UndoOfAResolvedSpellDoesNotCountAsAnotherCast)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Watcher", ZoneNames::TABLE), nullptr);
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    ASSERT_NE(bolt, nullptr);
    game->clearEntered(); // the cast itself is not what this test is about
    const size_t casts = game->getTurnHistory()->casts.size();
    ASSERT_GE(casts, size_t(1)) << "putting it on the stack is a cast";
    game->markCommandStart(); // the resolve below is its own command: undo gives back the history from before it
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, bolt, ges), Response::RespOk);
    ASSERT_EQ(zoneOf(p, ZoneNames::GRAVE)->getCards().size(), 1);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(game->getTurnHistory()->casts.size(), casts) << "undo is not a second cast";
    GameEventStorage offers;
    game->offerTriggers(offers);
    EXPECT_EQ(zoneOf(p, ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_TRUE(stackTokens(p).isEmpty()) << "no cast trigger is offered by the undo";
    GameEventStorage again;
    EXPECT_EQ(resolve(p, zoneOf(p, ZoneNames::STACK)->getCards().first(), again), Response::RespOk);
}

TEST_F(UndoFidelityTest, UndoOfAShufflePutsTheLibraryBackInItsExactOrder)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Shuffle", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(libraryIds(p), before) << "the shuffle changed the order";
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(libraryIds(p), before);
    EXPECT_EQ(count(p, ZoneNames::STACK, "Test Shuffle"), 1) << "the spell is back on the stack";
}

TEST_F(UndoFidelityTest, UndoOfALibrarySearchPutsTheFoundCardBackWhereItWas)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Search", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds(p);
    QSet<int> handBefore;
    for (const Server_Card *card : zoneOf(p, ZoneNames::HAND)->getCards()) {
        handBefore.insert(card->getId());
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_EQ(pick.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    ASSERT_GT(pick.prompt().options_size(), 0);
    GameEventStorage done;
    ASSERT_EQ(answer(p, pick.prompt().prompt_id(), {0}, done), Response::RespOk);
    Server_Card *found = nullptr;
    for (Server_Card *card : zoneOf(p, ZoneNames::HAND)->getCards()) {
        if (!handBefore.contains(card->getId())) {
            found = card;
        }
    }
    ASSERT_NE(found, nullptr) << "the picked card went to the hand";
    ASSERT_TRUE(before.contains(found->getId())) << "it came from the library";
    ASSERT_NE(libraryIds(p), before);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(libraryIds(p), before) << "the found card is back at its slot and the order is exact";
    EXPECT_EQ(count(p, ZoneNames::HAND, found->getName()), 0) << "the found card left the hand";
}

TEST_F(UndoFidelityTest, UndoOfATuckIntoTheLibraryGivesThePermanentBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Creature Bravo", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(p, "Test Tuck", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds(p);
    ASSERT_EQ(arrow(p, spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(p, ZoneNames::TABLE, "Test Creature Bravo"), 0) << "the permanent was tucked";
    EXPECT_EQ(libraryIds(p).size(), before.size() + 1);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(libraryIds(p), before) << "the order the shuffle replaced is back";
    EXPECT_EQ(count(p, ZoneNames::TABLE, "Test Creature Bravo"), 1) << "the permanent is back on the battlefield";
}

TEST_F(UndoFidelityTest, TwoShufflesUndoInReverseOrder)
{
    startGame();
    Server_Player *p = players[0];
    const QList<int> original = libraryIds(p);
    Server_Card *first = put(p, "Test Shuffle", ZoneNames::STACK);
    ASSERT_NE(first, nullptr);
    const int firstId = first->getId();
    GameEventStorage ges1;
    ASSERT_EQ(resolve(p, first, ges1), Response::RespOk);
    const QList<int> afterFirst = libraryIds(p);
    ASSERT_NE(afterFirst, original);
    Server_Card *second = put(p, "Test Shuffle", ZoneNames::STACK);
    ASSERT_NE(second, nullptr);
    const int secondId = second->getId();
    const QList<int> beforeSecond = libraryIds(p); // what the second shuffle replaces
    GameEventStorage ges2;
    ASSERT_EQ(resolve(p, second, ges2), Response::RespOk);
    ASSERT_NE(libraryIds(p), beforeSecond);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(libraryIds(p), beforeSecond) << "the second shuffle is undone first";
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    QList<int> expected = original;
    expected.removeAll(firstId);
    expected.removeAll(secondId); // both spells are on the stack again
    EXPECT_EQ(libraryIds(p), expected);
}

/// review-G6: undo of a resolve whose vote was expanded late (after the search it waits for, across a pause) puts the
/// library back in its exact order (the search's shuffle), takes the found card out of the hand, gives back the life
/// the vote's choice moved, and puts the spell back on the stack, once, for both segments.
TEST_F(UndoFidelityTest, UndoOfALateExpandedVoteUndoesTheSearchAndTheVote)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Search Vote", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int spellId = spell->getId();
    const QList<int> before = libraryIds(p);
    const int handBefore = zoneOf(p, ZoneNames::HAND)->getCards().size();
    const int lifeBefore[2] = {life(players[0]), life(players[1])};
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_EQ(pick.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    GameEventStorage searched;
    ASSERT_EQ(answer(p, pick.prompt().prompt_id(), {0}, searched), Response::RespOk)
        << refusalOf(searched).toStdString();
    ASSERT_EQ(zoneOf(p, ZoneNames::HAND)->getCards().size(), handBefore + 1) << "the search ran before the vote";
    for (int voter = 0; voter < 2; ++voter) {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr) << "voter " << voter;
        Server_Player *responder = pending->responderId == players[1]->getPlayerId() ? players[1] : players[0];
        EXPECT_EQ(responder, players[voter]);
        GameEventStorage voted;
        ASSERT_EQ(answer(responder, pending->promptId, {0}, voted), Response::RespOk) << refusalOf(voted).toStdString();
    }
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(life(players[0]), lifeBefore[0] + 3) << "Up won the vote";
    ASSERT_NE(libraryIds(p), before);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(libraryIds(p), before) << "the found card is back at its slot and the order is exact";
    EXPECT_EQ(zoneOf(p, ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(life(players[0]), lifeBefore[0]);
    EXPECT_EQ(life(players[1]), lifeBefore[1]);
    ASSERT_EQ(zoneOf(p, ZoneNames::STACK)->getCards().size(), 1) << "the spell is back on the stack, once";
    EXPECT_EQ(zoneOf(p, ZoneNames::STACK)->getCards().first()->getId(), spellId);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

QList<int> idsIn(Server_Player *player, const char *zone)
{
    QList<int> ids;
    for (const Server_Card *card : zoneOf(player, zone)->getCards()) {
        ids.append(card->getId());
    }
    return ids;
}

/// review-G6-L4: undo of a resolve that paused at a scry and then asked a late unless in the resumed segment puts the
/// creature back in the hand, the drawn card and the scried card back in their library slots, takes back the life the
/// declined unless gave, and puts the spell back on the stack, once, for both segments.
TEST_F(UndoFidelityTest, UndoOfAPauseBeforeALateUnlessUndoesBothSegments)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Creature Bravo", ZoneNames::HAND), nullptr);
    Server_Card *spell = put(p, "Test Scry Flash", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int spellId = spell->getId();
    const QList<int> library = libraryIds(p);
    const QList<int> hand = idsIn(p, ZoneNames::HAND);
    const QList<int> table = idsIn(p, ZoneNames::TABLE);
    const int lifeBefore = life(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    bool sawScry = false;
    for (int guard = 0;
         guard < 4 && game->getPendingResolve() && game->getPendingResolve()->spec.kind != PromptSpec::UnlessPay;
         ++guard) {
        // the creature pick (when the hand holds several), then the scry: keep the top card on top
        sawScry = sawScry || idsIn(p, ZoneNames::TABLE).size() > table.size();
        GameEventStorage answered;
        ASSERT_EQ(answer(p, game->getPendingResolve()->promptId, {0}, answered), Response::RespOk)
            << refusalOf(answered).toStdString();
    }
    EXPECT_TRUE(sawScry) << "the creature entered before the scry was asked";
    const PendingResolve *unless = game->getPendingResolve();
    ASSERT_NE(unless, nullptr);
    ASSERT_EQ(unless->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage declined;
    ASSERT_EQ(answer(p, unless->promptId, {1}, declined), Response::RespOk) << refusalOf(declined).toStdString();
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(life(p), lifeBefore + 2) << "declined: the effect happened";
    ASSERT_NE(libraryIds(p), library);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(libraryIds(p), library) << "the drawn card and the scried card are back in their slots";
    EXPECT_EQ(idsIn(p, ZoneNames::HAND), hand);
    EXPECT_EQ(idsIn(p, ZoneNames::TABLE), table);
    EXPECT_EQ(life(p), lifeBefore);
    ASSERT_EQ(zoneOf(p, ZoneNames::STACK)->getCards().size(), 1) << "the spell is back on the stack, once";
    EXPECT_EQ(zoneOf(p, ZoneNames::STACK)->getCards().first()->getId(), spellId);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

/// #3695 case 1: a card moved by hand while a prompt is open gets an entry of its own; answering the prompt pushes the
/// resolve record after it, so undoing both takes back both in order and neither is refused.
TEST_F(UndoFidelityTest, UndoOfAHandMoveDuringAPromptAndTheAnswerBothWork)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Creature Bravo", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(p, "Test Search", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_EQ(pick.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);

    const int bearId = bear->getId();
    GameCommand move;
    auto *mc = move.MutableExtension(Command_MoveCard::ext);
    mc->set_start_player_id(0);
    mc->set_start_zone(ZoneNames::HAND);
    mc->mutable_cards_to_move()->add_card()->set_card_id(bearId);
    mc->set_target_player_id(0);
    mc->set_target_zone(ZoneNames::TABLE);
    mc->set_x(0);
    mc->set_y(0);
    GameEventStorage moved;
    ResponseContainer rc(0);
    ASSERT_EQ(p->processGameCommand(move, rc, moved), Response::RespOk);
    ASSERT_EQ(zoneOf(p, ZoneNames::TABLE)->getCards().size(), 1);

    GameEventStorage answered;
    ASSERT_EQ(answer(p, pick.prompt().prompt_id(), {0}, answered), Response::RespOk)
        << refusalOf(answered).toStdString();
    ASSERT_EQ(zoneOf(p, ZoneNames::TABLE)->getCards().size(), 1);

    ASSERT_EQ(undoResolve(p), Response::RespOk) << "the prompt answer";
    ASSERT_EQ(undoResolve(p), Response::RespOk) << "the hand move";
    EXPECT_TRUE(zoneOf(p, ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_NE(zoneOf(p, ZoneNames::HAND)->getCard(bearId), nullptr);
}

/// A resolve command keeps its before-capture on the record: after undo every captured field is the same as before,
/// and after redo the same as the first after-state.
TEST_F(UndoFidelityTest, UndoAndRedoOfAResolveMatchTheCapturedStates)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bolt = put(p, "Test Bolt", ZoneNames::STACK);
    ASSERT_NE(bolt, nullptr);
    const gamestate::GameStateSnapshot before = gamestate::GameStateSnapshot::capture(game);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, bolt, ges), Response::RespOk);
    const gamestate::GameStateSnapshot after = gamestate::GameStateSnapshot::capture(game);
    ASSERT_EQ(life(p), 40 + 2);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(gamestate::GameStateSnapshot::capture(game).sameAs(before));
    ASSERT_EQ(resolve(p, bolt, ges), Response::RespOk);
    EXPECT_TRUE(gamestate::GameStateSnapshot::capture(game).sameAs(after));
}

/// #3695 case 1 with a paused prompt: a hand move made while the resolve waits joins the record the answer makes, so
/// undoing that record takes both the answer and the hand move back.
TEST_F(UndoFidelityTest, UndoOfAHandMoveDuringAPausedPromptTakesBothBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Creature Bravo", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(p, "Test Search Vote", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int bearId = bear->getId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_EQ(pick.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    GameEventStorage searched;
    ASSERT_EQ(answer(p, pick.prompt().prompt_id(), {0}, searched), Response::RespOk)
        << refusalOf(searched).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the vote waits for an answer";

    GameCommand move;
    auto *mc = move.MutableExtension(Command_MoveCard::ext);
    mc->set_start_player_id(0);
    mc->set_start_zone(ZoneNames::HAND);
    mc->mutable_cards_to_move()->add_card()->set_card_id(bearId);
    mc->set_target_player_id(0);
    mc->set_target_zone(ZoneNames::TABLE);
    mc->set_x(0);
    mc->set_y(0);
    GameEventStorage moved;
    ResponseContainer rc(0);
    ASSERT_EQ(p->processGameCommand(move, rc, moved), Response::RespOk);
    ASSERT_EQ(zoneOf(p, ZoneNames::TABLE)->getCards().size(), 1);

    for (int guard = 0; guard < 4 && game->getPendingResolve(); ++guard) {
        const PendingResolve *pending = game->getPendingResolve();
        Server_Player *responder = pending->responderId == players[1]->getPlayerId() ? players[1] : players[0];
        GameEventStorage answered;
        ASSERT_EQ(answer(responder, pending->promptId, {0}, answered), Response::RespOk)
            << refusalOf(answered).toStdString();
    }
    ASSERT_EQ(game->getPendingResolve(), nullptr);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(zoneOf(p, ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_NE(zoneOf(p, ZoneNames::HAND)->getCard(bearId), nullptr);
}

/// #4364 review: reconcile restores card ids in place after Switcheroo's steps exchanged control back; the clients
/// must be sent the restored state, not keep the ids the steps gave the creatures.
TEST_F(UndoFidelityTest, UndoOfSwitcherooResyncsClientsAndPutsBackTheOldCardIds)
{
    NEED_FORGE();
    startGame();
    Server_Card *bearA = put(players[0], "Test Creature Bravo", ZoneNames::TABLE);
    Server_Card *bearB = put(players[1], "Test Creature Bravo", ZoneNames::TABLE);
    ASSERT_NE(bearA, nullptr);
    ASSERT_NE(bearB, nullptr);
    const int idA = bearA->getId();
    const int idB = bearB->getId();
    Server_Card *swap = put(players[0], "Switcheroo", ZoneNames::STACK);
    ASSERT_NE(swap, nullptr);
    ASSERT_EQ(arrow(players[0], swap, bearA), Response::RespOk);
    ASSERT_EQ(arrow(players[0], swap, bearB), Response::RespOk);
    ASSERT_EQ(resolveViaCommand(players[0], swap), Response::RespOk);
    ASSERT_EQ(bearA->getZone(), zoneOf(players[1], ZoneNames::TABLE));
    ASSERT_EQ(bearB->getZone(), zoneOf(players[0], ZoneNames::TABLE));
    for (auto *ui : uis) {
        ui->sent.clear();
    }

    ASSERT_EQ(undoViaCommand(players[0]), Response::RespOk);
    EXPECT_EQ(bearA->getZone(), zoneOf(players[0], ZoneNames::TABLE));
    EXPECT_EQ(bearB->getZone(), zoneOf(players[1], ZoneNames::TABLE));
    EXPECT_EQ(bearA->getId(), idA);
    EXPECT_EQ(bearB->getId(), idB);
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(stateChanges(uis[i]), 1) << "player " << i << " must be resynced after reconcile changed the ids";
    }
}

/// #4364 review: Dark Ritual's undo step takes its three mana off the pool; the Swamp tapped after it must stay
/// tapped with its one mana.
TEST_F(UndoFidelityTest, UndoOfDarkRitualKeepsTheManaMadeAfterIt)
{
    NEED_FORGE();
    startGame();
    Server_Player *p = players[0];
    Server_Card *swamp = put(p, "Test Swamp", ZoneNames::TABLE);
    Server_Card *ritual = put(p, "Dark Ritual", ZoneNames::STACK);
    ASSERT_NE(swamp, nullptr);
    ASSERT_NE(ritual, nullptr);
    ASSERT_EQ(resolveViaCommand(p, ritual), Response::RespOk);
    ASSERT_EQ(manaCount(p, "b"), 3);
    ASSERT_EQ(tap(p, swamp), Response::RespOk);
    ASSERT_EQ(manaCount(p, "b"), 4);

    ASSERT_EQ(undoViaCommand(p), Response::RespOk);
    EXPECT_EQ(manaCount(p, "b"), 1) << "the Swamp's mana stays";
    EXPECT_TRUE(swamp->getTapped());
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_EQ(manaCount(p, "b"), 0);
    EXPECT_FALSE(swamp->getTapped());
}

/// #4364 review: Night's Whisper's life loss is put back by its step; the life paid for a land tapped after it stays
/// paid until that mana is undone.
TEST_F(UndoFidelityTest, UndoOfNightsWhisperKeepsTheLifePaidAfterIt)
{
    NEED_FORGE();
    startGame();
    Server_Player *p = players[0];
    Server_Card *coast = put(p, "Test Coast", ZoneNames::TABLE);
    Server_Card *whisper = put(p, "Night's Whisper", ZoneNames::STACK);
    ASSERT_NE(coast, nullptr);
    ASSERT_NE(whisper, nullptr);
    ASSERT_EQ(resolveViaCommand(p, whisper), Response::RespOk);
    ASSERT_EQ(life(p), 38);
    ASSERT_EQ(tap(p, coast), Response::RespOk);
    ASSERT_EQ(life(p), 37);
    ASSERT_EQ(manaCount(p, "g"), 1);

    ASSERT_EQ(undoViaCommand(p), Response::RespOk);
    EXPECT_EQ(life(p), 39) << "the life paid for the Coast stays paid";
    EXPECT_EQ(manaCount(p, "g"), 1);
    EXPECT_TRUE(coast->getTapped());
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_EQ(life(p), 40);
    EXPECT_EQ(manaCount(p, "g"), 0);
    EXPECT_FALSE(coast->getTapped());
}

/// #4364 review: persistent mana is put back once, and the history and pool of a later tap stay.
TEST_F(UndoFidelityTest, UndoOfPersistentManaKeepsALaterTapAndIsNotTakenBackTwice)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *swamp = put(p, "Test Swamp", ZoneNames::TABLE);
    Server_Card *vent = put(p, "Test Vent", ZoneNames::STACK);
    ASSERT_NE(swamp, nullptr);
    ASSERT_NE(vent, nullptr);
    ASSERT_EQ(resolveViaCommand(p, vent), Response::RespOk);
    EXPECT_EQ(p->getPersistentMana().total(), 6);
    ASSERT_EQ(tap(p, swamp), Response::RespOk);
    ASSERT_EQ(p->getManaActionsRecorded(), 1);
    ASSERT_EQ(manaCount(p, "b"), 1);

    ASSERT_EQ(undoViaCommand(p), Response::RespOk);
    EXPECT_EQ(manaCount(p, "r"), 0);
    EXPECT_EQ(manaCount(p, "b"), 1) << "the Swamp's mana stays";
    EXPECT_EQ(p->getPersistentMana().total(), 0);
    EXPECT_EQ(p->getManaActionsRecorded(), 1);
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_EQ(manaCount(p, "b"), 0);
    EXPECT_FALSE(swamp->getTapped());
}

/// #4364 review should-fix: undoing the second of two resolved persistent-mana spells leaves the first spell's kept
/// mana (reconcile restores 6; takeBackPersistentMana must not subtract it a second time).
TEST_F(UndoFidelityTest, UndoingTheSecondPersistentManaKeepsTheFirst)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *first = put(p, "Test Vent", ZoneNames::STACK);
    ASSERT_NE(first, nullptr);
    ASSERT_EQ(resolveViaCommand(p, first), Response::RespOk);
    ASSERT_EQ(p->getPersistentMana().total(), 6);
    Server_Card *second = put(p, "Test Vent", ZoneNames::STACK);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(resolveViaCommand(p, second), Response::RespOk);
    ASSERT_EQ(p->getPersistentMana().total(), 12);

    ASSERT_EQ(undoViaCommand(p), Response::RespOk);
    EXPECT_EQ(p->getPersistentMana().total(), 6) << "the first vent's kept mana stays";
    EXPECT_EQ(manaCount(p, "r"), 6);
    ASSERT_EQ(undoViaCommand(p), Response::RespOk);
    EXPECT_EQ(p->getPersistentMana().total(), 0);
    EXPECT_EQ(manaCount(p, "r"), 0);
}

/// #4364 review: the restricted-mana ledger puts back only the record's lot, keeping the one a later tap made.
TEST_F(UndoFidelityTest, UndoOfRestrictedManaKeepsALaterTap)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *forest = put(p, "Test Forest", ZoneNames::TABLE);
    Server_Card *spell = put(p, "Test Restricted", ZoneNames::STACK);
    ASSERT_NE(forest, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveViaCommand(p, spell), Response::RespOk);
    const int green = rules::ManaPool::indexOf(QLatin1Char('G'));
    ASSERT_EQ(manaCount(p, "g"), 1);
    ASSERT_EQ(p->restrictedMana().total(green), 1);
    ASSERT_EQ(tap(p, forest), Response::RespOk);
    ASSERT_EQ(manaCount(p, "g"), 2);
    ASSERT_EQ(p->getManaActionsRecorded(), 1);

    ASSERT_EQ(undoViaCommand(p), Response::RespOk);
    EXPECT_EQ(manaCount(p, "g"), 1) << "the Forest's mana stays";
    EXPECT_EQ(p->getManaActionsRecorded(), 1) << "the Forest's action stays in the history";
    EXPECT_EQ(p->restrictedMana().total(green), 0) << "only the record's restricted lot is gone";
    ASSERT_EQ(undoMana(p), Response::RespOk);
    EXPECT_EQ(manaCount(p, "g"), 0);
    EXPECT_FALSE(forest->getTapped());
}

/// #4364 review nit: releasing a folded record releases the holds of its members too.
TEST_F(UndoFidelityTest, ReleasingAFoldedRecordReleasesItsMembersHolds)
{
    startGame();
    const Server_Card *key = reinterpret_cast<const Server_Card *>(quintptr(0x123456));
    auto outerDelta = std::make_shared<gamestate::GameStateDelta>();
    auto memberDelta = std::make_shared<gamestate::GameStateDelta>();
    ResolveRecord outer;
    outer.delta = outerDelta;
    ResolveRecord member;
    member.delta = memberDelta;
    outer.members.push_back(member);
    game->snapshotRegistry().hold(outerDelta.get(), {key});
    game->snapshotRegistry().hold(memberDelta.get(), {key});
    ASSERT_TRUE(game->snapshotRegistry().isReferenced(key));

    game->releaseEntry(outer);
    EXPECT_FALSE(game->snapshotRegistry().isReferenced(key)) << "the member's hold is released with the outer entry";
}

/// #4364 review nit: two records of one command each change life, then the server advances a step. Undoing the second
/// record leaves the first's loss to undo once, not the second record's loss a second time.
TEST_F(UndoFidelityTest, UndoingTwoLifeRecordsOfOneCommandBeforeAStepAdvanceRestoresLife)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_EQ(life(p), 40);
    const int phaseBefore = game->getActivePhase();
    {
        undoentries::Scope scope(game, p->getPlayerId(), QStringLiteral("Resolve two life records"));
        GameEventStorage ges;
        ResolveRecord first;
        first.noSpell = true;
        first.spellName = QStringLiteral("First life loss");
        first.casterPlayerId = p->getPlayerId();
        first.beforeCapture = undoentries::recordBeforeForCapture(game);
        p->changeLife(-2, ges);
        game->pushResolveRecord(first);

        ResolveRecord second;
        second.noSpell = true;
        second.spellName = QStringLiteral("Second life loss");
        second.casterPlayerId = p->getPlayerId();
        second.beforeCapture = undoentries::recordBeforeForCapture(game);
        p->changeLife(-3, ges);
        game->pushResolveRecord(second);
        game->offerTriggers(ges); // what a command does after its work, before the server's step advance

        game->autoPassSteps(ges, false, false, true);
        ASSERT_NE(game->getActivePhase(), phaseBefore) << "the server must advance a step";
        scope.finish();
    }
    ASSERT_EQ(life(p), 35);

    ASSERT_EQ(undoViaCommand(p), Response::RespOk);
    EXPECT_EQ(life(p), 38) << "undoing the second record puts back its 3 life";
    ASSERT_EQ(undoViaCommand(p), Response::RespOk);
    EXPECT_EQ(life(p), 40) << "undoing the first record puts back its 2 life, not the second record's as well";
}

} // namespace
