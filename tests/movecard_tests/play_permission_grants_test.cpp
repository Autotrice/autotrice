/** @file play_permission_grants_test.cpp
 *  @brief FLASHBACK-GRANT: effects and statics that give graveyard cards Flashback, `ReplaceGraveyard$ Exile`, and the
 *         play permissions of an Effect that remember a chosen, imprinted or graveyard card, carry a gate or last as
 *         long as their source is controlled. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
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
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/play_permission_static.h>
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
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"sorcery", "Name:Test Sorcery\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"instant", "Name:Test Instant\nManaCost:U\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 2\n"},
    {"costless", "Name:Test Costless\nManaCost:no cost\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 3\n"},
    {"echo", "Name:Yard Echo\nManaCost:R\nTypes:Sorcery\n"
             "A:SP$ Pump | ValidTgts$ Instant.YouCtrl,Sorcery.YouCtrl | TgtZone$ Graveyard | TgtPrompt$ Select | "
             "KW$ Flashback | PumpZone$ Graveyard\n"},
    {"flames", "Name:Yard Flames\nManaCost:R\nTypes:Sorcery\n"
               "A:SP$ PumpAll | ValidCards$ Instant.YouCtrl,Sorcery.YouCtrl | KW$ Flashback | PumpZone$ Graveyard\n"},
    {"sage", "Name:Yard Sage\nManaCost:2\nTypes:Creature Wizard\nPT:3/4\n"
             "S:Mode$ Continuous | Affected$ Instant.YouOwn,Sorcery.YouOwn | AffectedZone$ Graveyard | "
             "AddKeyword$ Flashback\n"},
    {"lessons", "Name:Yard Lessons\nManaCost:2\nTypes:Creature Wizard\nPT:1/1\n"
                "S:Mode$ Continuous | Affected$ Instant.YouOwn,Sorcery.YouOwn | AffectedZone$ Graveyard | "
                "AddKeyword$ Flashback:1\n"},
    {"revenant", "Name:Yard Revenant\nManaCost:3\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"
                 "S:Mode$ Continuous | Affected$ Card.Self | EffectZone$ Graveyard | AffectedZone$ Graveyard | "
                 "AddKeyword$ Flashback:2 G\n"},
    {"medium", "Name:Yard Medium\nManaCost:2\nTypes:Creature Wizard\nPT:3/4\n"
               "S:Mode$ Continuous | Affected$ Instant.YouOwn,Sorcery.YouOwn | Condition$ PlayerTurn | "
               "ReplaceGraveyard$ Exile | MayPlay$ True | MayPlayLimit$ 1 | EffectZone$ Battlefield | "
               "AffectedZone$ Graveyard\n"},
    {"pass", "Name:Yard Pass\nManaCost:2\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | MayPlay$ True\n"},
    {"gated",
     "Name:Gated Impulse\nManaCost:R\nTypes:Sorcery\n"
     "A:SP$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
     "SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | ForgetOnMoved$ Exile\n"
     "SVar:STPlay:Mode$ Continuous | MayPlay$ True | EffectZone$ Command | Affected$ Card.IsRemembered | "
     "AffectedZone$ Exile | IsPresent$ Creature.YouCtrl\n"},
    {"chosen",
     "Name:Chosen Impulse\nManaCost:R\nTypes:Sorcery\n"
     "A:SP$ Dig | Defined$ You | DigNum$ 2 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
     "SubAbility$ DBChoose\n"
     "SVar:DBChoose:DB$ ChooseCard | Choices$ Card.IsRemembered | ChoiceZone$ Exile | Mandatory$ True | "
     "SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ ChosenCard | "
     "ForgetOnMoved$ Exile\n"
     "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"},
    {"tinker", "Name:Yard Tinker\nManaCost:1\nTypes:Creature Human\nPT:1/2\n"
               "A:AB$ Effect | Cost$ T | TgtZone$ Graveyard | ValidTgts$ Creature.YouOwn | RememberObjects$ Targeted | "
               "StaticAbilities$ STPlay | ExileOnMoved$ Graveyard\n"
               "SVar:STPlay:Mode$ Continuous | MayPlay$ True | EffectZone$ Command | Affected$ Card.IsRemembered | "
               "AffectedZone$ Graveyard\n"},
    {"keeper", "Name:Exile Keeper\nManaCost:1\nTypes:Creature Human\nPT:1/2\n"
               "A:AB$ Dig | Cost$ T | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
               "RememberChanged$ True | SubAbility$ DBEffect\n"
               "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | "
               "ForgetOnMoved$ Exile | Duration$ AsLongAsControl\n"
               "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"},
    {"vessel", "Name:Imprint Vessel\nManaCost:1\nTypes:Creature Golem\nPT:1/1\n"
               "A:AB$ Effect | Cost$ T | StaticAbilities$ STPlay | RememberObjects$ Imprinted | ForgetOnMoved$ Exile\n"
               "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString text = QString::fromUtf8(script[1]);
        deck.addCard(text.mid(5, text.indexOf(QLatin1Char('\n')) - 5), "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayPermissionGrantsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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

    /// Moves the first card called @p name between zones outside any command (not a play); returns the moved card.
    Server_Card *place(Server_Player *player, const QString &name, const char *fromZone, const char *toZone)
    {
        const QList<Server_Card *> cards = zone(player, fromZone)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            Server_Card *card = cards[index];
            if (card->getName() == name) {
                const QList<Server_Card *> before = zone(player, toZone)->getCards();
                CardToMove cm;
                cm.set_card_id(QString(fromZone) == ZoneNames::DECK ? index : card->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, fromZone), {&cm}, zone(player, toZone), 0, 0),
                          Response::RespOk);
                for (Server_Card *c : zone(player, toZone)->getCards()) {
                    if (!before.contains(c)) {
                        return c;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << fromZone;
        return nullptr;
    }

    /// A manual Command_MoveCard through the command path, as a client sends it.
    Response::ResponseCode
    play(Server_Player *player, const char *fromZone, Server_Card *card, const char *toZone = "table")
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(fromZone);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(toZone);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    int landsPlayed(int playerId)
    {
        return game->getTurnHistory()->landPlays.value(playerId, 0);
    }

    QList<serverrules::PlayPermission> permissions(int playerId)
    {
        return serverrules::playPermissionsOf(game, server.library, playerId);
    }

    Server_Player *activePlayer()
    {
        return players[game->getActivePlayer()];
    }

    /// Aims @p spell (on player 0's stack) at @p target, as a client's arrow does.
    void aim(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    /// Resolves through the command path, answering each prompt with its first option.
    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        for (int guard = 0; guard < 5; ++guard) {
            GameEventStorage ges;
            const auto code = player->processGameCommand(command, rc, ges);
            int promptId = -1;
            for (const auto *item : ges.getGameEventList()) {
                if (item->getGameEvent().HasExtension(Event_PromptRequest::ext)) {
                    promptId = int(item->getGameEvent().GetExtension(Event_PromptRequest::ext).prompt().prompt_id());
                }
            }
            ges.sendToGame(game);
            if (code != Response::RespOk || promptId < 0) {
                return code;
            }
            command.Clear();
            auto *answer = command.MutableExtension(Command_PromptResponse::ext);
            answer->set_prompt_id(promptId);
            answer->add_option(0);
        }
        return Response::RespInternalError;
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Activates ability 0 of @p card and returns the ability on the stack.
    Server_Card *activate(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        const auto stack = zone(player, ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    bool maySee(Server_Player *player, const Server_Card *card)
    {
        for (const auto &p : permissions(player->getPlayerId())) {
            if (p.cardId == card->getId() && p.zone == card->getZone()->getName() &&
                p.cardPlayerId == card->getZone()->getPlayer()->getPlayerId()) {
                return true;
            }
        }
        return false;
    }

    Server_Player *opponent()
    {
        return players[1 - game->getActivePlayer()];
    }
};

QStringList reasonsOf(const char *const *script)
{
    const auto parsed = rules::CardScript::parse(QString::fromUtf8(script[1]));
    const auto report = rules::checkSupport(parsed.faces.first());
    QStringList out = report.vetoReasons;
    for (const auto &entry : report.abilities) {
        out += entry.reasons;
    }
    return out;
}

TEST(PlayPermissionGrantsSupport, TheNewFormsAreAutomated)
{
    for (const auto &script : kScripts) {
        const QStringList reasons = reasonsOf(script);
        EXPECT_TRUE(reasons.isEmpty()) << script[0] << ": " << reasons.join(',').toStdString();
    }
}

TEST(PlayPermissionGrantsSupport, NearMissesStayManual)
{
    auto pump = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    const QString one = "SP$ Pump | ValidTgts$ Sorcery.YouCtrl | TgtZone$ Graveyard | PumpZone$ Graveyard | KW$ ";
    EXPECT_TRUE(pump((one + "Flashback").toLatin1()).isEmpty());
    EXPECT_TRUE(pump((one + "Flashback:R").toLatin1()).isEmpty()) << "a plain-mana flashback cost is read (#2632)";
    EXPECT_FALSE(pump((one + "Flashback:Sac<1/Creature>").toLatin1()).isEmpty());
    EXPECT_FALSE(pump((one + "Flashback:X R").toLatin1()).isEmpty());
    EXPECT_FALSE(pump((one + "Flashback:").toLatin1()).isEmpty());
    EXPECT_FALSE(pump((one + "Escape").toLatin1()).isEmpty());
    EXPECT_FALSE(pump((one + "Flashback | Duration$ Permanent").toLatin1()).isEmpty());
    EXPECT_FALSE(pump("SP$ Pump | Defined$ Equipped | PumpZone$ Graveyard | KW$ Flashback").isEmpty());
    EXPECT_FALSE(pump("SP$ Pump | ValidTgts$ Sorcery.YouCtrl | PumpZone$ Graveyard | KW$ Flashback").isEmpty());
    EXPECT_TRUE(pump("SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | NumDef$ 1").isEmpty()); // ordinary pumps as before

    auto card = [](const QString &line) {
        const QByteArray text = ("Name:T\nManaCost:2\nTypes:Creature\nPT:1/1\n" + line + "\n").toUtf8();
        const char *script[2] = {"t", text.constData()};
        return reasonsOf(script);
    };
    const QString yard = "S:Mode$ Continuous | Affected$ Sorcery.YouOwn | AffectedZone$ Graveyard | ";
    EXPECT_TRUE(card(yard + "AddKeyword$ Flashback").isEmpty());
    EXPECT_TRUE(card(yard + "AddKeyword$ Flashback:R").isEmpty()) << "a plain-mana flashback cost is read (R2b)";
    // A granted Flashback whose cost the server can't pay is no longer carried as informational (#4248): it reports
    // the family by name, and another keyword beside it still stays manual.
    const QStringList sacrificeCost = card(yard + "AddKeyword$ Flashback:Sac<1/Creature>");
    EXPECT_TRUE(sacrificeCost.contains(QStringLiteral("zone-keyword:Flashback")))
        << sacrificeCost.join(',').toStdString();
    const QStringList xCost = card(yard + "AddKeyword$ Flashback:X R");
    EXPECT_TRUE(xCost.contains(QStringLiteral("zone-keyword:Flashback"))) << xCost.join(',').toStdString();
    EXPECT_FALSE(card(yard + "AddKeyword$ Flashback & Trample").isEmpty());
    EXPECT_TRUE(card(yard + "MayPlay$ True | ReplaceGraveyard$ Library")
                    .contains("static:MayPlay:mayplay:param.ReplaceGraveyard"));

    auto effect = [&](const QString &link, const QString &gate) {
        return card("A:AB$ Effect | Cost$ T | StaticAbilities$ STPlay | " + link +
                    "\nSVar:X:Count$CardCounters.P1P1\n"
                    "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | "
                    "AffectedZone$ Graveyard" +
                    gate);
    };
    const QString targeted = "ValidTgts$ Card.YouOwn | RememberObjects$ Targeted | TgtZone$ ";
    EXPECT_TRUE(effect(targeted + "Graveyard", QString()).isEmpty());
    EXPECT_FALSE(effect(targeted + "Hand", QString()).isEmpty());
    // A gate that reads the effect's source can't be judged from the stored permission.
    EXPECT_TRUE(effect(targeted + "Graveyard", " | CheckSVar$ X | SVarCompare$ GE1")
                    .contains("static:MayPlay:effect-condition"));
}

TEST_F(PlayPermissionGrantsTest, TargetedFlashbackIsOfferedToItsOwnerThisTurnOnly)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *sorcery = place(me, "Test Sorcery", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *instant = place(me, "Test Instant", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *echo = place(me, "Yard Echo", ZoneNames::DECK, ZoneNames::STACK);
    aim(me, echo, sorcery);
    ASSERT_EQ(resolve(me, echo), Response::RespOk);
    EXPECT_TRUE(maySee(me, sorcery));
    EXPECT_FALSE(maySee(me, instant));
    EXPECT_FALSE(maySee(opponent(), sorcery));

    ASSERT_EQ(undo(me), Response::RespOk);
    EXPECT_FALSE(maySee(me, sorcery));

    echo = zone(me, ZoneNames::STACK)->getCards().first();
    bool aimed = false; // the undone spell may keep its arrow
    for (const auto *arrow : me->getArrows()) {
        aimed = aimed || arrow->getStartCard() == echo;
    }
    if (!aimed) {
        aim(me, echo, sorcery);
    }
    ASSERT_EQ(resolve(me, echo), Response::RespOk);
    ASSERT_TRUE(maySee(me, sorcery));
    ASSERT_EQ(nextTurn(me), Response::RespOk);
    EXPECT_FALSE(maySee(me, sorcery));
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
}

TEST_F(PlayPermissionGrantsTest, AFlashbackSpellIsExiledAndItsUndoPutsItBackOnTheStack)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *instant = place(me, "Test Instant", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *echo = place(me, "Yard Echo", ZoneNames::DECK, ZoneNames::STACK);
    aim(me, echo, instant);
    ASSERT_EQ(resolve(me, echo), Response::RespOk);
    ASSERT_TRUE(maySee(me, instant));
    ASSERT_EQ(play(me, ZoneNames::GRAVE, instant, ZoneNames::STACK), Response::RespOk);
    Server_Card *spell = zone(me, ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(spell->getName(), QStringLiteral("Test Instant"));
    EXPECT_TRUE(spell->getExileInsteadOfGrave());
    ASSERT_EQ(resolve(me, spell), Response::RespOk);
    ASSERT_EQ(zone(me, ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(me, ZoneNames::EXILE)->getCards().first()->getName(), QStringLiteral("Test Instant"));
    ASSERT_EQ(undo(me), Response::RespOk);
    EXPECT_TRUE(zone(me, ZoneNames::EXILE)->getCards().isEmpty());
    ASSERT_EQ(zone(me, ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_TRUE(zone(me, ZoneNames::STACK)->getCards().first()->getExileInsteadOfGrave());
}

TEST_F(PlayPermissionGrantsTest, ACardThatLeftAndCameBackLostItsFlashback)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *instant = place(me, "Test Instant", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *echo = place(me, "Yard Echo", ZoneNames::DECK, ZoneNames::STACK);
    aim(me, echo, instant);
    ASSERT_EQ(resolve(me, echo), Response::RespOk);
    ASSERT_TRUE(maySee(me, instant));
    Server_Card *inHand = place(me, "Test Instant", ZoneNames::GRAVE, ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    Server_Card *back = place(me, "Test Instant", ZoneNames::HAND, ZoneNames::GRAVE);
    EXPECT_FALSE(maySee(me, back));
}

TEST_F(PlayPermissionGrantsTest, EachMatchingCardGainsFlashbackButNotOneWithoutAManaCost)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *sorcery = place(me, "Test Sorcery", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *instant = place(me, "Test Instant", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *costless = place(me, "Test Costless", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *bear = place(me, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *theirs = place(opponent(), "Test Instant", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *flames = place(me, "Yard Flames", ZoneNames::DECK, ZoneNames::STACK);
    ASSERT_EQ(resolve(me, flames), Response::RespOk);
    EXPECT_TRUE(maySee(me, sorcery));
    EXPECT_TRUE(maySee(me, instant));
    EXPECT_FALSE(maySee(me, costless));
    EXPECT_FALSE(maySee(me, bear));
    EXPECT_FALSE(maySee(me, theirs));
    EXPECT_TRUE(permissions(opponent()->getPlayerId()).isEmpty());
    // The spell itself and later cards weren't in the graveyard when it resolved (CR 611.2c).
    EXPECT_EQ(permissions(me->getPlayerId()).size(), 2);
    ASSERT_EQ(undo(me), Response::RespOk);
    EXPECT_TRUE(permissions(me->getPlayerId()).isEmpty());
}

TEST_F(PlayPermissionGrantsTest, AStaticGivesFlashbackWhileItIsOnTheBattlefield)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *instant = place(me, "Test Instant", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *costless = place(me, "Test Costless", ZoneNames::DECK, ZoneNames::GRAVE);
    EXPECT_FALSE(maySee(me, instant));
    place(me, "Yard Sage", ZoneNames::DECK, ZoneNames::TABLE);
    EXPECT_TRUE(maySee(me, instant));
    EXPECT_FALSE(maySee(me, costless));
    EXPECT_FALSE(maySee(opponent(), instant));
    place(me, "Yard Sage", ZoneNames::TABLE, ZoneNames::HAND);
    EXPECT_FALSE(maySee(me, instant));
    place(me, "Yard Sage", ZoneNames::HAND, ZoneNames::TABLE);
    ASSERT_TRUE(maySee(me, instant));
    ASSERT_EQ(play(me, ZoneNames::GRAVE, instant, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(zone(me, ZoneNames::STACK)->getCards().last()->getExileInsteadOfGrave());
}

TEST_F(PlayPermissionGrantsTest, ACostedFlashbackGrantReachesCardsWithoutAManaCostAndUndoes)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *costless = place(me, "Test Costless", ZoneNames::DECK, ZoneNames::GRAVE);
    EXPECT_FALSE(maySee(me, costless));
    place(me, "Yard Lessons", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(maySee(me, costless)) << "the granted cost replaces the missing mana cost";
    ASSERT_EQ(play(me, ZoneNames::GRAVE, costless, ZoneNames::STACK), Response::RespOk);
    Server_Card *spell = zone(me, ZoneNames::STACK)->getCards().last();
    EXPECT_TRUE(spell->getExileInsteadOfGrave());
    ASSERT_EQ(resolve(me, spell), Response::RespOk);
    ASSERT_EQ(zone(me, ZoneNames::EXILE)->getCards().size(), 1);
    ASSERT_EQ(undo(me), Response::RespOk);
    EXPECT_TRUE(zone(me, ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_TRUE(zone(me, ZoneNames::STACK)->getCards().first()->getExileInsteadOfGrave());
}

TEST_F(PlayPermissionGrantsTest, AGraveyardHostGrantsItselfFlashbackOnlyWhileInTheGraveyard)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *revenant = place(me, "Yard Revenant", ZoneNames::DECK, ZoneNames::HAND);
    EXPECT_FALSE(maySee(me, revenant));
    place(me, "Yard Revenant", ZoneNames::HAND, ZoneNames::GRAVE);
    ASSERT_TRUE(maySee(me, revenant));
    ASSERT_EQ(play(me, ZoneNames::GRAVE, revenant, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(zone(me, ZoneNames::STACK)->getCards().last()->getExileInsteadOfGrave());
}

TEST_F(PlayPermissionGrantsTest, AnotherPermissionLeavesTheSpellUnmarked)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *instant = place(me, "Test Instant", ZoneNames::DECK, ZoneNames::GRAVE);
    place(me, "Yard Sage", ZoneNames::DECK, ZoneNames::TABLE);
    place(me, "Yard Pass", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_TRUE(maySee(me, instant));
    ASSERT_EQ(play(me, ZoneNames::GRAVE, instant, ZoneNames::STACK), Response::RespOk);
    EXPECT_FALSE(zone(me, ZoneNames::STACK)->getCards().last()->getExileInsteadOfGrave());
}

TEST_F(PlayPermissionGrantsTest, ReplaceGraveyardExilesTheOneSpellATurn)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *instant = place(me, "Test Instant", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *sorcery = place(me, "Test Sorcery", ZoneNames::DECK, ZoneNames::GRAVE);
    place(me, "Yard Medium", ZoneNames::DECK, ZoneNames::TABLE);
    place(opponent(), "Yard Medium", ZoneNames::DECK, ZoneNames::TABLE);
    place(opponent(), "Test Instant", ZoneNames::DECK, ZoneNames::GRAVE);
    EXPECT_TRUE(permissions(opponent()->getPlayerId()).isEmpty()) << "only during its controller's turn";
    ASSERT_TRUE(maySee(me, instant));
    ASSERT_TRUE(maySee(me, sorcery));
    ASSERT_EQ(play(me, ZoneNames::GRAVE, instant, ZoneNames::STACK), Response::RespOk);
    Server_Card *spell = zone(me, ZoneNames::STACK)->getCards().last();
    EXPECT_TRUE(spell->getExileInsteadOfGrave());
    EXPECT_FALSE(maySee(me, sorcery)) << "once each turn";
    ASSERT_EQ(resolve(me, spell), Response::RespOk);
    EXPECT_EQ(zone(me, ZoneNames::EXILE)->getCards().size(), 1);
}

TEST_F(PlayPermissionGrantsTest, AGatedEffectPermissionFollowsTheTable)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *impulse = place(me, "Gated Impulse", ZoneNames::DECK, ZoneNames::STACK);
    ASSERT_EQ(resolve(me, impulse), Response::RespOk);
    ASSERT_EQ(zone(me, ZoneNames::EXILE)->getCards().size(), 1);
    Server_Card *exiled = zone(me, ZoneNames::EXILE)->getCards().first();
    place(opponent(), "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    EXPECT_FALSE(maySee(me, exiled));
    Server_Card *mine =
        place(me, exiled->getName() == "Test Bear" ? "Yard Sage" : "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    EXPECT_TRUE(maySee(me, exiled));
    EXPECT_FALSE(maySee(opponent(), exiled));
    place(me, mine->getName(), ZoneNames::TABLE, ZoneNames::HAND);
    EXPECT_FALSE(maySee(me, exiled));
    place(me, mine->getName(), ZoneNames::HAND, ZoneNames::TABLE);
    EXPECT_TRUE(maySee(me, exiled)) << "the grant itself lasts the turn";
    ASSERT_EQ(undo(me), Response::RespOk);
    EXPECT_TRUE(permissions(me->getPlayerId()).isEmpty());
}

TEST_F(PlayPermissionGrantsTest, OnlyTheChosenCardMayBePlayed)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *impulse = place(me, "Chosen Impulse", ZoneNames::DECK, ZoneNames::STACK);
    ASSERT_EQ(resolve(me, impulse), Response::RespOk);
    const auto exiled = zone(me, ZoneNames::EXILE)->getCards();
    ASSERT_EQ(exiled.size(), 2);
    EXPECT_NE(maySee(me, exiled[0]), maySee(me, exiled[1]));
    EXPECT_TRUE(permissions(opponent()->getPlayerId()).isEmpty());
    ASSERT_EQ(undo(me), Response::RespOk);
    EXPECT_TRUE(permissions(me->getPlayerId()).isEmpty());
}

TEST_F(PlayPermissionGrantsTest, AnEffectRemembersItsTargetInAGraveyard)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *bear = place(me, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *tinker = place(me, "Yard Tinker", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *ability = activate(me, tinker);
    ASSERT_NE(ability, nullptr);
    aim(me, ability, bear);
    ASSERT_EQ(resolve(me, ability), Response::RespOk);
    EXPECT_TRUE(maySee(me, bear));
    EXPECT_FALSE(maySee(opponent(), bear));
    ASSERT_EQ(nextTurn(me), Response::RespOk);
    EXPECT_FALSE(maySee(me, bear));
}

TEST_F(PlayPermissionGrantsTest, APermissionForAsLongAsYouControlTheSourceEndsWithIt)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *keeper = place(me, "Exile Keeper", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *ability = activate(me, keeper);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(resolve(me, ability), Response::RespOk);
    ASSERT_EQ(zone(me, ZoneNames::EXILE)->getCards().size(), 1);
    Server_Card *exiled = zone(me, ZoneNames::EXILE)->getCards().first();
    ASSERT_TRUE(maySee(me, exiled));
    ASSERT_EQ(nextTurn(me), Response::RespOk);
    EXPECT_TRUE(maySee(me, exiled)) << "it lasts past the turn";
    place(me, "Exile Keeper", ZoneNames::TABLE, ZoneNames::HAND);
    place(me, "Exile Keeper", ZoneNames::HAND, ZoneNames::TABLE);
    EXPECT_FALSE(maySee(me, exiled)) << "a keeper that came back is a new one";
}

TEST_F(PlayPermissionGrantsTest, WithTheSourceGoneNothingIsGranted)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *keeper = place(me, "Exile Keeper", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *ability = activate(me, keeper);
    ASSERT_NE(ability, nullptr);
    place(me, "Exile Keeper", ZoneNames::TABLE, ZoneNames::HAND);
    resolve(me, ability); // refused or without effect: either way nothing may be played
    EXPECT_TRUE(permissions(me->getPlayerId()).isEmpty());
}

TEST_F(PlayPermissionGrantsTest, AnEffectRemembersTheImprintedCards)
{
    startGame();
    Server_Player *me = activePlayer();
    Server_Card *bear = place(me, "Test Bear", ZoneNames::DECK, ZoneNames::EXILE);
    Server_Card *other = place(me, "Test Instant", ZoneNames::DECK, ZoneNames::EXILE);
    Server_Card *vessel = place(me, "Imprint Vessel", ZoneNames::DECK, ZoneNames::TABLE);
    vessel->setImprintedCards({bear});
    Server_Card *ability = activate(me, vessel);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(resolve(me, ability), Response::RespOk);
    EXPECT_TRUE(maySee(me, bear));
    EXPECT_FALSE(maySee(me, other));
    ASSERT_EQ(undo(me), Response::RespOk);
    EXPECT_FALSE(maySee(me, bear));
}

} // namespace

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
