/** @file opposition_agent_fixture.h
 *  @brief Shared fixture for the Opposition Agent tests (t8-985, t8-986): three players, the card's real Forge lines,
 *         made-up search, mill and creature cards. Each test file defines the `rng` global the server library reads.
 *  @ingroup Tests
 */

#ifndef OPPOSITION_AGENT_FIXTURE_H
#define OPPOSITION_AGENT_FIXTURE_H

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMetaObject>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_player.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

extern RNG_Abstract *rng; // defined by each test file, referenced by the server_remote library

namespace opposition_agent_test
{

/// Opposition Agent's script as Forge ships it (o/opposition_agent.txt).
inline const char *kAgentScript =
    "Name:Opposition Agent\nManaCost:2 B\nTypes:Creature Human Rogue\nPT:3/2\nK:Flash\n"
    "S:Mode$ Continuous | Affected$ Opponent | ControlOpponentsSearchingLibrary$ You | Description$ You control your "
    "opponents while they're searching their libraries.\n"
    "R:Event$ Moved | ValidCard$ Card.OppOwn | FoundSearchingLibrary$ True | Origin$ Library | ReplaceWith$ RepExile | "
    "ActiveZones$ Battlefield | Description$ While an opponent is searching their library, they exile each card they "
    "find. You may play those cards for as long as they remain exiled, and you may spend mana as though it were mana "
    "of any color to cast them.\n"
    "SVar:RepExile:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard | "
    "SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | Duration$ Permanent | StaticAbilities$ MayPlay | RememberObjects$ ReplacedCard | "
    "ForgetOnMoved$ Exile\n"
    "SVar:MayPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
    "MayPlayIgnoreColor$ True | Description$ You may play those cards for as long as they remain exiled, and you may "
    "spend mana as though it were mana of any color to cast them.\n"
    "AI:RemoveDeck:Random\n";

inline const char *kScripts[][2] = {
    {"o/opposition_agent.txt", kAgentScript},
    // A tutor for any card of one's own library, to the hand.
    {"t/test_seek.txt", "Name:Test Seek\nManaCost:1\nTypes:Sorcery\n"
                        "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | ChangeNum$ 1 | "
                        "Shuffle$ True\n"},
    {"t/test_mill.txt", "Name:Test Mill\nManaCost:1\nTypes:Sorcery\nA:SP$ Mill | NumCards$ 2 | Defined$ You\n"},
    // A tutor that puts the found card on top of the library (Vampiric Tutor, Worldly Tutor).
    {"t/test_top_tutor.txt", "Name:Test Top Tutor\nManaCost:1\nTypes:Sorcery\n"
                             "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | LibraryPosition$ 0 | "
                             "ChangeType$ Card | ChangeNum$ 1 | Shuffle$ True\n"},
    // A search that already exiles the found card.
    {"t/test_exile_seek.txt", "Name:Test Exile Seek\nManaCost:1\nTypes:Sorcery\n"
                              "A:SP$ ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Card | "
                              "ChangeNum$ 1 | Shuffle$ True\n"},
    // A search that exiles the found card face down (Hoarding Broodlord, Beseech the Mirror).
    {"t/test_face_down_seek.txt", "Name:Test Face Down Seek\nManaCost:1\nTypes:Sorcery\n"
                                  "A:SP$ ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Card | "
                                  "ChangeNum$ 1 | Shuffle$ True | ExileFaceDown$ True\n"},
    // A face-down search with a later link that remembers the exiled card and may play it (Hoarding Broodlord).
    {"t/test_remember_seek.txt",
     "Name:Test Remember Seek\nManaCost:1\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | Shuffle$ True | "
     "ExileFaceDown$ True | RememberChanged$ True | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | Duration$ Permanent | StaticAbilities$ MayPlay | RememberObjects$ Remembered | "
     "ForgetOnMoved$ Exile\n"
     "SVar:MayPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"},
    // A face-down search with a later link that moves the remembered exiled card to the searcher's hand (Beseech
    // the Mirror's last link).
    {"t/test_return_seek.txt",
     "Name:Test Return Seek\nManaCost:1\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | Shuffle$ True | "
     "ExileFaceDown$ True | RememberChanged$ True | SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | Origin$ Exile | Destination$ Hand | Defined$ Remembered | Hidden$ True\n"},
    // A search that gives the found card to another player (Yavimaya Dryad).
    {"t/test_gift_seek.txt", "Name:Test Gift Seek\nManaCost:1 G\nTypes:Sorcery\n"
                             "A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBChange\n"
                             "SVar:DBChange:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
                             "ChangeType$ Card | ChangeNum$ 1 | GainControl$ Targeted | Tapped$ True | "
                             "ShuffleNonMandatory$ True\n"},
    // A search that adds counters to the found card (Neoform).
    {"t/test_counter_seek.txt", "Name:Test Counter Seek\nManaCost:1\nTypes:Sorcery\n"
                                "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
                                "ChangeType$ Creature | ChangeNum$ 1 | WithCountersType$ P1P1 | Shuffle$ True\n"},
    {"t/test_bear.txt", "Name:Test Bear\nManaCost:G\nTypes:Creature Bear\nPT:2/2\n"},
    {"f/forest.txt", "Name:Forest\nTypes:Basic Land Forest\n"},
};

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class RecordingUserInterface : public Server_AbstractUserInterface
{
public:
    RecordingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
                reasons +=
                    QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()) + QLatin1Char('\n');
            }
            if (event.HasExtension(Event_PromptRequest::ext)) {
                prompts.append(event.GetExtension(Event_PromptRequest::ext).prompt());
            }
            if (event.HasExtension(Event_GameStateChanged::ext)) {
                states.append(event.GetExtension(Event_GameStateChanged::ext));
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QString reasons;
    QList<ServerInfo_Prompt> prompts;
    QList<Event_GameStateChanged> states;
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

inline std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Opposition Agent", "Opposition Agent", "Test Seek", "Test Seek", "Test Mill",
                             "Test Top Tutor", "Test Exile Seek", "Test Face Down Seek", "Test Remember Seek",
                             "Test Return Seek", "Test Gift Seek", "Test Counter Seek", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kPlayers = 3;
constexpr int kMainPhase = 3;

class OppositionAgentTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[kPlayers];
    ServerInfo_User spectatorUser;
    RecordingUserInterface *uis[kPlayers] = {};
    RecordingUserInterface *spectatorUi = nullptr;
    Server_AbstractParticipant *spectator = nullptr;
    Server_Game *game = nullptr;
    Server_Player *players[kPlayers] = {};
    Server_Player *a = nullptr; ///< the active player, who controls the Agent
    Server_Player *b = nullptr; ///< the opponent who searches
    Server_Player *c = nullptr;
    ResponseContainer rc{0};

    void SetUp() override;

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        delete spectatorUi;
    }

    void startGame(bool withSpectator = false)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = kPlayers,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = true,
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
        if (withSpectator) {
            spectatorUi = new RecordingUserInterface(&server, spectatorUser);
            game->addPlayer(spectatorUi, rc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
            for (auto *participant : game->getParticipants()) {
                if (participant->getUserInterface() == spectatorUi) {
                    spectator = participant;
                    break;
                }
            }
            ASSERT_NE(spectator, nullptr);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < kPlayers; ++i) {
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
        const int active = players[0]->getPlayerId() == game->getActivePlayer()   ? 0
                           : players[1]->getPlayerId() == game->getActivePlayer() ? 1
                                                                                  : 2;
        a = players[active];
        b = players[(active + 1) % kPlayers];
        c = players[(active + 2) % kPlayers];
        GameCommand phase;
        phase.MutableExtension(Command_SetActivePhase::ext)->set_phase(kMainPhase);
        ASSERT_EQ(send(a, phase), Response::RespOk);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static Server_CardZone *zone(const Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int count(const Server_Player *player, const char *name)
    {
        return zone(player, name)->getCards().size();
    }

    /// Moves the first card called @p name from the hand or library into @p to, outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *source = zone(player, from);
            for (int i = 0; i < source->getCards().size(); ++i) {
                Server_Card *card = source->getCards().at(i);
                if (card->getName() == name) {
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : card->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, source, {&move}, zone(player, to), 0, 0), Response::RespOk);
                    return zone(player, to)->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p card from where it is to @p to of the same player, outside any command.
    static void relocate(Server_Player *player, Server_Card *card, const char *to)
    {
        Server_CardZone *from = card->getZone();
        CardToMove move;
        move.set_card_id(from->getName() == QLatin1String(ZoneNames::DECK) ? from->getCards().indexOf(card)
                                                                           : card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, from, {&move}, zone(player, to), 0, 0), Response::RespOk);
    }

    Response::ResponseCode move(Server_Player *mover,
                                const Server_Player *from,
                                const char *fromZone,
                                Server_Card *card,
                                const Server_Player *to,
                                const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(fromZone);
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return send(mover, command);
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    /// @p searcher casts the spell called @p name and resolves it; returns who the open prompt is for (-1 for none).
    int castSpell(Server_Player *searcher, const QString &name)
    {
        Server_Card *spell = place(searcher, name, ZoneNames::STACK);
        if (!spell) {
            return -1;
        }
        EXPECT_EQ(resolve(searcher, spell), Response::RespOk) << reasons().toStdString();
        const PendingResolve *prompt = game->getPendingResolve();
        return prompt ? prompt->responderId : -1;
    }

    /// @p searcher casts Test Seek and resolves it; returns who the open prompt is for (-1 for none).
    int castSeek(Server_Player *searcher)
    {
        return castSpell(searcher, QStringLiteral("Test Seek"));
    }

    /// Points @p spell on the stack at @p target.
    Response::ResponseCode arrowToPlayer(Server_Player *caster, const Server_Card *spell, const Server_Player *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(target->getPlayerId());
        return send(caster, command);
    }

    /// The first library card of @p owner called @p name.
    static Server_Card *inLibrary(const Server_Player *owner, const QString &name)
    {
        for (Server_Card *card : zone(owner, ZoneNames::DECK)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// The open prompt's option index whose card is @p card, or whose label contains @p label; -1 for none.
    int optionFor(const Server_Card *card, const QString &label = QString()) const
    {
        const PendingResolve *prompt = game->getPendingResolve();
        if (!prompt) {
            return -1;
        }
        for (int i = 0; i < prompt->spec.options.size(); ++i) {
            const PromptOption &option = prompt->spec.options.at(i);
            // A library card's option names its position, so the key (its id) is what identifies it.
            if ((card && option.key == QStringLiteral("c%1").arg(card->getId())) ||
                (!label.isEmpty() && option.label.contains(label))) {
                return i;
            }
        }
        return -1;
    }

    Response::ResponseCode answer(Server_Player *who, int option)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        if (!prompt || option < 0) {
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(prompt->promptId);
        cmd->add_option(option);
        return send(who, command);
    }

    QList<int> permitted(const Server_Player *player)
    {
        QList<int> ids;
        for (const auto &p : serverrules::playPermissionsOf(game, server.library, player->getPlayerId())) {
            ids.append(p.cardId);
        }
        return ids;
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *found : player->getCounters()) {
            if (found->getName() == name) {
                return found;
            }
        }
        return nullptr;
    }

    Response::ResponseCode pay(Server_Player *player, const Server_Card *spell)
    {
        GameCommand command;
        command.MutableExtension(Command_PayCost::ext)->set_card_id(spell->getId());
        return send(player, command);
    }

    QString reasons() const
    {
        QString out;
        for (const auto *ui : uis) {
            out += ui->reasons;
        }
        return out;
    }

    /// Has @p searcher cast Test Seek with an Agent on @p agentController's battlefield and picks @p name for them.
    /// Returns the found card.
    Server_Card *findWithAgent(Server_Player *agentController, Server_Player *searcher, const QString &name)
    {
        Server_Card *found = inLibrary(searcher, name);
        EXPECT_NE(found, nullptr);
        EXPECT_EQ(castSeek(searcher), agentController->getPlayerId()) << "the Agent's controller makes the choices";
        EXPECT_EQ(answer(agentController, optionFor(found)), Response::RespOk) << reasons().toStdString();
        return found;
    }
};

inline void OppositionAgentTest::SetUp()
{
    rng = &testRng;
    for (const auto &[path, text] : kScripts) {
        server.library.addScript(path, text);
    }
    for (int i = 0; i < kPlayers; ++i) {
        users[i].set_name(std::string("Player") + char('A' + i));
        users[i].set_user_level(ServerInfo_User::IsRegistered);
        uis[i] = new RecordingUserInterface(&server, users[i]);
    }
    spectatorUser.set_name("Spectator");
    spectatorUser.set_user_level(ServerInfo_User::IsRegistered);
}

} // namespace opposition_agent_test

#endif
