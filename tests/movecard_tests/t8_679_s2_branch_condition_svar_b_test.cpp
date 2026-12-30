/** @file t8_679_s2_branch_condition_svar_b_test.cpp
 *  @brief Branch conditions Herald's Reveille, Piece It Together and Rampaging Geoderm read: the parser accepts them.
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
rules::FaceSupport supportOf(const char *text)
{
    return rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(text)).faces.value(0));
}
void expectNoBranchGap(const char *text)
{
    const rules::FaceSupport support = supportOf(text);
    EXPECT_FALSE(support.abilities.isEmpty());
    for (const auto &ability : support.abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty()) << "REASONS " << ability.reasons.join(" ; ").toStdString();
    }
}
} // namespace

TEST(BranchConditionSVarB, HeraldsReveille)
{
    expectNoBranchGap(
        "Name:Herald's Reveille\n"
        "ManaCost:U\n"
        "Types:Sorcery\n"
        "A:SP$ Branch | BranchConditionSVar$ PlayerCountPropertyYou$ExploredThisTurn | TrueSubAbility$ DBSeek | "
        "FalseSubAbility$ DBDraw | SpellDescription$ Draw a card. If a permanent you controlled explored this turn, "
        "seek a Merfolk card instead.\n"
        "SVar:DBSeek:DB$ Seek | Type$ Merfolk\n"
        "SVar:DBDraw:DB$ Draw\n"
        "DeckHints:Type$Merfolk\n"
        "Oracle:Draw a card. If a permanent you controlled explored this turn, seek a Merfolk card instead.\n");
}

// Intensity (a perpetual per-card count) has no server state, so the Branch stays manual.
TEST(BranchConditionSVarB, PieceItTogetherStaysManual)
{
    const rules::FaceSupport support =
        supportOf("Name:Piece It Together\n"
                  "ManaCost:U\n"
                  "Types:Sorcery\n"
                  "K:Starting intensity:1\n"
                  "A:SP$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ EQ4 | TrueSubAbility$ "
                  "DBExtraTurn | FalseSubAbility$ DBDraw | SpellDescription$ Draw a card. If CARDNAME's intensity is "
                  "4, instead take an extra turn after this one. Perpetually increase CARDNAME's intensity and the "
                  "intensity of cards named Piece It Together in your graveyard, hand, and library by 1.\n"
                  "SVar:DBDraw:DB$ Draw | SubAbility$ DBIntensify\n"
                  "SVar:DBExtraTurn:DB$ AddTurn | NumTurns$ 1 | SubAbility$ DBIntensify\n"
                  "SVar:DBIntensify:DB$ Intensify | AllDefined$ Card.Self,Card.inZoneGraveyard+namedPiece It "
                  "Together+YouOwn,Card.inZoneHand+namedPiece It Together+YouOwn,Card.inZoneLibrary+namedPiece It "
                  "Together+YouOwn\n"
                  "SVar:X:Count$Intensity\n"
                  "DeckNeeds:Name$Piece It Together\n"
                  "Oracle:Starting intensity 1\\nDraw a card. If Piece It Together's intensity is 4, instead take an "
                  "extra turn after this one.\\nPerpetually increase Piece It Together's intensity and the intensity "
                  "of cards named Piece It Together in your graveyard, hand, and library by 1.\n");
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities[0].reasons.contains("param:Branch.BranchConditionSVar"));
}

TEST(BranchConditionSVarB, AttackingBattleIsNoForANonAttackingCreature)
{
    using rules::Match;
    rules::CardFacts card;
    card.types = {"Creature"};
    card.typesKnown = true;
    card.attacking = false;
    const rules::ValidSelector sel = rules::ValidSelector::parse("Creature.attackingBattle");
    ASSERT_TRUE(sel.isSupported());
    EXPECT_EQ(sel.matches(card), Match::No);
}

TEST(BranchConditionSVarB, RampagingGeoderm)
{
    expectNoBranchGap(
        "Name:Rampaging Geoderm\n"
        "ManaCost:2 R G\n"
        "Types:Creature Dinosaur Beast\n"
        "PT:3/3\n"
        "K:Trample\n"
        "K:Haste\n"
        "T:Mode$ AttackersDeclared | AttackingPlayer$ You | Execute$ TrigPump | TriggerZones$ Battlefield | "
        "TriggerDescription$ Whenever you attack, target attacking creature gets +1/+1 until end of turn. If it's "
        "attacking a battle, put a +1/+1 counter on it instead.\n"
        "SVar:TrigPump:DB$ Branch | ValidTgts$ Creature.attacking | TgtPrompt$ Select target attacking creature | "
        "BranchConditionSVar$ X | TrueSubAbility$ PutCounter | FalseSubAbility$ Pump | AILogic$ TgtAttacker\n"
        "SVar:PutCounter:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1\n"
        "SVar:Pump:DB$ Pump | Defined$ Targeted | NumAtt$ +1 | NumDef$ +1\n"
        "SVar:X:Targeted$Valid Card.attackingBattle\n"
        "DeckHas:Ability$Counters\n"
        "Oracle:Trample, haste\\nWhenever you attack, target attacking creature gets +1/+1 until end of turn. If it's "
        "attacking a battle, put a +1/+1 counter on it instead.\n");
}

namespace
{

class FirstRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUi : public Server_AbstractUserInterface
{
public:
    QuietUi(Server *server, const ServerInfo_User &info) : Server_AbstractUserInterface(server)
    {
        setUserInfo(info);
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

class ScriptServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

// Rampaging Geoderm's trigger, on a plain attacker: the Branch reads whether the targeted attacker attacks a battle.
const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"fortress", "Name:Test Fortress\nManaCost:3\nTypes:Battle Siege\nDefense:4\n"},
    {"geoderm",
     "Name:Test Geoderm\nManaCost:2 R G\nTypes:Creature Dinosaur Beast\nPT:3/3\n"
     "T:Mode$ AttackersDeclared | AttackingPlayer$ You | Execute$ TrigPump | TriggerZones$ Battlefield\n"
     "SVar:TrigPump:DB$ Branch | ValidTgts$ Creature.attacking | TgtPrompt$ Select target attacking creature | "
     "BranchConditionSVar$ X | TrueSubAbility$ PutCounter | FalseSubAbility$ Pump\n"
     "SVar:PutCounter:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1\n"
     "SVar:Pump:DB$ Pump | Defined$ Targeted | NumAtt$ +1 | NumDef$ +1\n"
     "SVar:X:Targeted$Valid Card.attackingBattle\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Geoderm", "main");
    deck.addCard("Test Fortress", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class GeodermBranchTest : public ::testing::Test
{
protected:
    FirstRng testRng;
    ScriptServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUi *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};
    std::string refusal;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, QString::fromUtf8(text));
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUi(&server, users[i]);
        }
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
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *place(Server_Player *player, const QString &name)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            EXPECT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                Response::RespOk);
            for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                if (!before.contains(card)) {
                    return card;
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
        refusal.clear();
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                refusal += event.GetExtension(Event_GameLogNotice::ext).reason() + "; ";
            }
        }
        ges.sendToGame(game);
        return response;
    }

    Server_Card *offer()
    {
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Player 0 attacks with the Geoderm (the attacker is its own trigger's target) at player 1, or at the battle.
    /// Returns the offered trigger.
    Server_Card *attack(bool atBattle, Server_Card *&geoderm)
    {
        geoderm = place(players[0], "Test Geoderm");
        Server_Card *fortress = place(players[1], "Test Fortress");
        game->setActivePhase(5);
        Command_DeclareAttacker cmd;
        cmd.set_card_id(geoderm->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(atBattle ? fortress->getId() : -1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges2;
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges2), Response::RespOk);
        ges2.sendToGame(game);
        return offer();
    }

    Response::ResponseCode resolveWithTarget(Server_Card *trigger, const Server_Card *target)
    {
        GameCommand arrow;
        auto *a = arrow.MutableExtension(Command_CreateArrow::ext);
        a->set_start_player_id(0);
        a->set_start_zone(ZoneNames::STACK);
        a->set_start_card_id(trigger->getId());
        a->set_target_player_id(0);
        a->set_target_zone(ZoneNames::TABLE);
        a->set_target_card_id(target->getId());
        EXPECT_EQ(send(players[0], arrow), Response::RespOk) << refusal;
        GameCommand resolve;
        resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(trigger->getId());
        return send(players[0], resolve);
    }

    static int counterTotal(const Server_Card *card)
    {
        int total = 0;
        for (int n : card->getCounters()) {
            total += n;
        }
        return total;
    }

    bool pumped(const Server_Card *card) const
    {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.targetPlayerId == 0 && buff.targetCardId == card->getId()) {
                return true;
            }
        }
        return false;
    }
};

TEST_F(GeodermBranchTest, AttackingABattlePutsACounterAndUndoesExactly)
{
    Server_Card *geoderm = nullptr;
    Server_Card *trigger = attack(true, geoderm);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(resolveWithTarget(trigger, geoderm), Response::RespOk) << refusal;
    EXPECT_EQ(counterTotal(geoderm), 1);
    EXPECT_FALSE(pumped(geoderm));
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk) << refusal;
    EXPECT_EQ(counterTotal(geoderm), 0);
    EXPECT_FALSE(pumped(geoderm));
}

TEST_F(GeodermBranchTest, AttackingAPlayerPumpsInsteadAndUndoesExactly)
{
    Server_Card *geoderm = nullptr;
    Server_Card *trigger = attack(false, geoderm);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(resolveWithTarget(trigger, geoderm), Response::RespOk) << refusal;
    EXPECT_EQ(counterTotal(geoderm), 0);
    EXPECT_TRUE(pumped(geoderm));
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk) << refusal;
    EXPECT_EQ(counterTotal(geoderm), 0);
    EXPECT_FALSE(pumped(geoderm));
}
