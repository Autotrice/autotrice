/** @file play_duration_proto_test.cpp
 *  @brief Every PlayDuration is sent to the clients as a value the protocol has (#4495): a client drops one it doesn't
 *         know. The card scripts are the real ones, without their texts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_trigger_offers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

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
    {"dragonhawk",
     "Name:Dragonhawk, Fate's Tempest\n"
     "ManaCost:3 R R\n"
     "Types:Legendary Creature Bird Dragon\n"
     "PT:5/5\n"
     "K:Flying\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDig\n"
     "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigDig | TriggerZones$ Battlefield | Secondary$ True\n"
     "SVar:TrigDig:DB$ Dig | Defined$ You | DigNum$ X | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ "
     "True | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ Play | SubAbility$ "
     "DBDelayedTrigger | ForgetOnMoved$ Exile | Duration$ UntilYourNextEndStep\n"
     "SVar:Play:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"
     "SVar:DBDelayedTrigger:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | "
     "RememberObjects$ Remembered | Execute$ TrigDamage | SubAbility$ DBCleanup\n"
     "SVar:TrigDamage:DB$ DamageAll | ValidPlayers$ Player.Opponent | NumDmg$ Y\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Count$Valid Permanent.Creature+YouCtrl+powerGE4\n"
     "SVar:Y:Count$ValidExile Card.IsTriggerRemembered/Twice\n"},
    {"rocco", "Name:Rocco, Street Chef\n"
              "ManaCost:R G W\n"
              "Types:Legendary Creature Elf Druid\n"
              "PT:2/4\n"
              "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigExile\n"
              "SVar:TrigExile:DB$ Dig | Defined$ Player | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
              "RememberChanged$ True | SubAbility$ DBEffect\n"
              "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | Duration$ "
              "UntilYourNextEndStep | SubAbility$ DBCleanup | ForgetOnMoved$ Exile\n"
              "SVar:STPlay:Mode$ Continuous | MayPlay$ True | MayPlayPlayer$ CardOwner | Affected$ Card.IsRemembered | "
              "AffectedZone$ Exile\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
              "T:Mode$ SpellCast | ValidCard$ Card.wasCastFromExile | ValidActivatingPlayer$ Player | TriggerZones$ "
              "Battlefield | Execute$ TrigCounter\n"
              "T:Mode$ LandPlayed | Origin$ Exile | ValidCard$ Land | TriggerZones$ Battlefield | Execute$ TrigCounter "
              "| Secondary$ True\n"
              "SVar:TrigCounter:DB$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ "
              "DBTokenFood\n"
              "SVar:DBTokenFood:DB$ Token | TokenScript$ c_a_food_sac | TokenOwner$ You\n"},
    {"cannonade", "Name:Brazen Cannonade\n"
                  "ManaCost:3 R\n"
                  "Types:Enchantment\n"
                  "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
                  "Creature.attacking+YouCtrl | Execute$ TrigDamage | TriggerZones$ Battlefield\n"
                  "SVar:TrigDamage:DB$ DealDamage | Defined$ Opponent | NumDmg$ 2\n"
                  "T:Mode$ Phase | Phase$ Main2 | ValidPlayer$ You | TriggerZones$ Battlefield | CheckSVar$ RaidTest | "
                  "Execute$ TrigExile\n"
                  "SVar:TrigExile:DB$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ "
                  "True | SubAbility$ DBEffect\n"
                  "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ Play | SubAbility$ "
                  "DBCleanup | ExileOnMoved$ Exile | Duration$ UntilEndOfCombatYourNextTurn\n"
                  "SVar:Play:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                  "SVar:RaidTest:Count$AttackersDeclared\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

constexpr int kMain1 = 3;
constexpr int kMain2 = 9;
constexpr int kEnd = 10;

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Dragonhawk, Fate's Tempest", "main");
    deck.addCard("Rocco, Street Chef", "main");
    deck.addCard("Brazen Cannonade", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayDurationProtoTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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
        game->setActivePlayer(0);
        game->setActivePhase(kMain1);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to, outside any command.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size() && qstrcmp(from, to) != 0; ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(i); // hidden zones address a card by position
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

    /// Player 0 moves @p card from the graveyard to the battlefield with a client's command, which offers its enters
    /// triggers.
    Response::ResponseCode enter(const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(0);
        cmd->set_start_zone(ZoneNames::GRAVE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(0);
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode phase(int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    }

    /// Resolves the one trigger on offer to player 0.
    void resolveOffer()
    {
        QList<Server_Card *> offers;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offers.append(card);
            }
        }
        ASSERT_EQ(offers.size(), 1);
        Command_ResolveCard cmd;
        cmd.set_card_id(offers[0]->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }

    /// What a client reads from @p playerId's play_state: the name of each permission's duration, "" for one that has
    /// no value the protocol knows (proto2 drops those while parsing).
    QList<std::string> durationsRead(int playerId)
    {
        ServerInfo_PlayerProperties sent;
        players[playerId]->getProperties(sent, false);
        ServerInfo_PlayerProperties read;
        EXPECT_TRUE(read.ParseFromString(sent.SerializeAsString()));
        QList<std::string> names;
        for (const ServerInfo_PlayPermission &permission : read.play_state().permissions()) {
            names.append(permission.has_duration()
                             ? std::string(ServerInfo_PlayPermission::Duration_Name(permission.duration()))
                             : std::string());
        }
        return names;
    }
};

// The compiler checks that no PlayDuration is left out of the mapping; this checks that each goes to its own value.
TEST_F(PlayDurationProtoTest, EveryDurationIsReadAsItsOwnValue)
{
    using serverrules::PlayDuration;
    const QList<QPair<PlayDuration, std::string>> all = {
        {PlayDuration::ThisTurn, "THIS_TURN"},
        {PlayDuration::UntilYourNextTurn, "UNTIL_YOUR_NEXT_TURN"},
        {PlayDuration::WhileSource, "WHILE_SOURCE"},
        {PlayDuration::UntilEndOfYourNextTurn, "UNTIL_END_OF_YOUR_NEXT_TURN"},
        {PlayDuration::UntilYourNextEndStep, "UNTIL_YOUR_NEXT_END_STEP"},
        {PlayDuration::UntilEndOfCombatOfYourNextTurn, "UNTIL_END_OF_COMBAT_OF_YOUR_NEXT_TURN"},
    };
    EXPECT_EQ(ServerInfo_PlayPermission::Duration_descriptor()->value_count(), all.size());
    const Server_Card *card = put(players[0], "Test Bear", ZoneNames::EXILE);
    for (const auto &[duration, name] : all) {
        serverrules::PlayPermission grant;
        grant.playerId = 0;
        grant.cardPlayerId = 0;
        grant.zone = ZoneNames::EXILE;
        grant.cardId = card->getId();
        grant.duration = duration;
        grant.epoch = game->getTurnHistoryEpoch();
        grant.lapseEpoch = grant.epoch + 2;
        game->getPlayBook().add(grant); // the same card and source: it replaces the one before
        EXPECT_EQ(durationsRead(0), QList<std::string>{name});
    }
}

TEST_F(PlayDurationProtoTest, DragonhawkSendsUntilYourNextEndStep)
{
    ASSERT_EQ(enter(put(players[0], "Dragonhawk, Fate's Tempest", ZoneNames::GRAVE)), Response::RespOk);
    resolveOffer(); // exiles one card: Dragonhawk is the only creature with power 4 or greater
    EXPECT_EQ(durationsRead(0), QList<std::string>{"UNTIL_YOUR_NEXT_END_STEP"});
    EXPECT_TRUE(durationsRead(1).isEmpty());
}

TEST_F(PlayDurationProtoTest, RoccoSendsUntilYourNextEndStepToEachPlayer)
{
    put(players[0], "Rocco, Street Chef", ZoneNames::TABLE);
    ASSERT_EQ(phase(kEnd), Response::RespOk);
    resolveOffer();
    EXPECT_EQ(durationsRead(0), QList<std::string>{"UNTIL_YOUR_NEXT_END_STEP"});
    EXPECT_EQ(durationsRead(1), QList<std::string>{"UNTIL_YOUR_NEXT_END_STEP"});
}

TEST_F(PlayDurationProtoTest, BrazenCannonadeSendsUntilEndOfCombatOfYourNextTurn)
{
    put(players[0], "Brazen Cannonade", ZoneNames::TABLE);
    TriggerEvent attack; // raid: a creature attacked this turn
    attack.kind = rules::TriggerSpec::Event::Attacks;
    attack.controllerId = 0;
    attack.defenderPlayerId = 1;
    attack.subject = put(players[0], "Test Bear", ZoneNames::TABLE);
    game->noteAttackDeclared(attack);
    ASSERT_EQ(phase(kMain2), Response::RespOk);
    resolveOffer();
    EXPECT_EQ(durationsRead(0), QList<std::string>{"UNTIL_END_OF_COMBAT_OF_YOUR_NEXT_TURN"});
}

} // namespace
