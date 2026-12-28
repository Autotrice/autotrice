/**
 * @file train_t5b_trig_modes_batch_test.cpp
 * @brief T5b trigger modes batch: the Once/All variants of modes that already exist (BecomesTargetOnce,
 *        CounterAddedAll, CounterTypeAddedAll, Milled / MilledOnce / MilledAll, LifeLostAll, SacrificedOnce, TapAll,
 *        UntapAll, AttackerBlockedOnce).
 *        Made-up cards in Forge syntax only.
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
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/trigger_mode.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"elf", "Name:Test Elf\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\n"},
    // TapAll / UntapAll: the watchers are artifacts, so the effects' creature selectors never tap them.
    {"tap_watch", "Name:Test Tap Watch\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ TapAll | ValidCards$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"untap_watch", "Name:Test Untap Watch\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ UntapAll | ValidCards$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                    "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // SacrificedOnce: once for several sacrificed creatures.
    {"sac_watch", "Name:Test Sac Watch\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ SacrificedOnce | ValidCard$ Creature | ValidPlayer$ You | TriggerZones$ Battlefield | "
                  "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // LifeLostAll: once for several players, summing the life lost.
    {"life_watch", "Name:Test Life Watch\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ LifeLostAll | ValidPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ Z\nSVar:Z:TriggerCount$LifeAmount\n"},
    // CounterAddedAll / CounterTypeAddedAll: once for counters on several permanents, summing the counters.
    {"counter_watch", "Name:Test Counter Watch\nManaCost:2\nTypes:Artifact\n"
                      "T:Mode$ CounterAddedAll | CounterType$ P1P1 | Valid$ Creature.YouCtrl | TriggerZones$ "
                      "Battlefield | Execute$ TrigLife\n"
                      "SVar:TrigLife:DB$ GainLife | LifeAmount$ Z\nSVar:Z:TriggerCount$Amount\n"},
    {"type_watch", "Name:Test Type Watch\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ CounterTypeAddedAll | ValidObject$ Creature.YouCtrl | TriggerZones$ Battlefield | "
                   "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ Z\nSVar:Z:TriggerCount$Amount\n"},
    // Milled: per card; MilledOnce / MilledAll: once for the whole mill.
    {"mill_watch", "Name:Test Mill Watch\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ Milled | ValidPlayer$ Player | ValidCard$ Card | TriggerZones$ Battlefield | "
                   "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"mill_once", "Name:Test Mill Once\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ MilledOnce | ValidPlayer$ Player | ValidCard$ Card | TriggerZones$ Battlefield | "
                  "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"mill_all", "Name:Test Mill All\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ MilledAll | ValidPlayer$ Player | ValidCard$ Card | TriggerZones$ Battlefield | "
                 "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // BecomesTargetOnce: a permanent you control is targeted.
    {"target_watch", "Name:Test Target Watch\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ BecomesTargetOnce | ValidTarget$ Creature.YouCtrl | TriggerZones$ Battlefield | "
                     "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // AttackerBlockedOnce, parse-level only here: a blocked creature you control.
    {"block_watch", "Name:Test Block Watch\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ AttackerBlockedOnce | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | "
                    "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Driven effects: untargeted, so one resolve changes several permanents.
    {"tap_all", "Name:Test Tap All\nManaCost:0\nTypes:Sorcery\nA:SP$ TapAll | ValidCards$ Creature.YouCtrl\n"},
    {"untap_all", "Name:Test Untap All\nManaCost:0\nTypes:Sorcery\nA:SP$ UntapAll | ValidCards$ Creature.YouCtrl\n"},
    {"sac_all", "Name:Test Sac All\nManaCost:0\nTypes:Sorcery\nA:SP$ SacrificeAll | ValidCards$ Creature.YouCtrl\n"},
    {"lose_life", "Name:Test Lose Life\nManaCost:0\nTypes:Sorcery\nA:SP$ LoseLife | Defined$ Player | LifeAmount$ 1\n"},
    {"counter_all", "Name:Test Counter All\nManaCost:0\nTypes:Sorcery\n"
                    "A:SP$ PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 2\n"},
    {"mill_three", "Name:Test Mill Three\nManaCost:0\nTypes:Sorcery\nA:SP$ Mill | NumCards$ 3 | Defined$ You\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
};

const char *kDeckNames[] = {"Test Bear",        "Test Elf",         "Test Tap Watch",     "Test Untap Watch",
                            "Test Sac Watch",   "Test Life Watch",  "Test Counter Watch", "Test Type Watch",
                            "Test Mill Watch",  "Test Mill Once",   "Test Mill All",      "Test Target Watch",
                            "Test Block Watch", "Test Tap All",     "Test Untap All",     "Test Sac All",
                            "Test Lose Life",   "Test Counter All", "Test Mill Three",    "Test Bolt"};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : kDeckNames) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrigModesBatchTest : public ::testing::Test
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
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    /// Moves the first card called @p name from the library or hand to @p to (a zone name).
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index);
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

    /// Resolves the untargeted spell @p name put on @p player's stack.
    void resolveSpell(Server_Player *player, const QString &name)
    {
        Server_Card *spell = place(player, name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(resolveCmd(player, spell), Response::RespOk);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    Response::ResponseCode arrowTo(Server_Player *from, Server_Card *spell, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode declareAttacker(Server_Player *player, Server_Card *card, int defenderId)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defenderId);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmStep(Server_Player *player, Command_ConfirmCombat::Step step)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(step);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode declareBlocker(Server_Player *player, Server_Card *blocker, Server_Card *attacker)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(0);
        cmd.set_attacker_card_id(attacker->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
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

    static int offersNamed(Server_Player *player, const QString &name)
    {
        int count = 0;
        for (Server_Card *offer : offers(player)) {
            count += offer->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// The triggers one offer token stands for: several events of one script share a token.
    static int membersNamed(Server_Player *player, const QString &name)
    {
        int count = 0;
        for (Server_Card *offer : offers(player)) {
            count += offer->getName() == name ? offer->getOfferCount() : 0;
        }
        return count;
    }

    static QString offersSummary(Server_Player *players[3])
    {
        QStringList seen;
        for (int p = 0; p < 3; ++p) {
            for (Server_Card *offer : offers(players[p])) {
                seen.append(QStringLiteral("%1@%2(%3)")
                                .arg(offer->getName(), players[p]->getPlayerName())
                                .arg(offer->getOfferCount()));
            }
        }
        return seen.join(QLatin1Char(';'));
    }

    /// Resolves every offer on @p player's stack so the next command starts clean.
    void drainOffers(Server_Player *player)
    {
        for (Server_Card *offer : offers(player)) {
            ASSERT_EQ(resolveCmd(player, offer), Response::RespOk);
        }
    }
};

using BatchScope = rules::TriggerSpec::BatchScope;

/// Every Once/All API parses without a reason of its own.
TEST(TrigModesBatchParse, EveryBatchApiParses)
{
    const QList<QPair<const char *, const char *>> lines = {
        {"TapAll", "ValidCards$ Creature.YouCtrl"},
        {"UntapAll", "ValidCards$ Permanent.YouCtrl | ValidPlayer$ You | Phase$ Untap | PlayerTurn$ True"},
        {"SacrificedOnce", "ValidCard$ Food | ValidPlayer$ You"},
        {"LifeLostAll", "ValidPlayer$ Opponent"},
        {"BecomesTargetOnce", "ValidTarget$ Creature.YouCtrl | ValidSource$ SpellAbility.OppCtrl"},
        {"AttackerBlockedOnce", "ValidCard$ Creature.YouCtrl"},
        {"CounterAddedAll", "CounterType$ P1P1 | Valid$ Creature.YouCtrl"},
        {"CounterTypeAddedAll", "ValidObject$ Creature.YouCtrl"},
        {"Milled", "ValidPlayer$ Player | ValidCard$ Card.nonLand"},
        {"MilledOnce", "ValidPlayer$ Opponent | ValidCard$ Card"},
        {"MilledAll", "ValidPlayer$ Player | ValidCard$ Card.nonLand"},
    };
    for (const auto &[api, params] : lines) {
        const QString text = QStringLiteral("Mode$ %1 | %2 | Execute$ TrigLife")
                                 .arg(QString::fromLatin1(api), QString::fromLatin1(params));
        const rules::TriggerSpec spec = rules::TriggerSpec::parse(rules::ScriptAbility::parse(text));
        EXPECT_TRUE(spec.supported()) << api << spec.unsupported.join(QLatin1Char(',')).toStdString();
        // Milled is offered per milled card (a plain ZoneChanged event); every other variant batches.
        if (qstrcmp(api, "Milled") == 0) {
            EXPECT_EQ(spec.batchScope, BatchScope::None) << api;
        } else {
            EXPECT_NE(spec.batchScope, BatchScope::None)
                << api << " is a Once/All variant and must ask for a batch offer";
        }
    }
}

/// A parameter the batch reader does not know still keeps the trigger manual.
TEST(TrigModesBatchParse, UnreadParameterStaysManual)
{
    const rules::TriggerSpec spec = rules::TriggerSpec::parse(
        rules::ScriptAbility::parse(QStringLiteral("Mode$ TapAll | ValidPlayer$ You | Execute$ TrigLife")));
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger-param:TapAll.ValidPlayer")))
        << spec.unsupported.join(QLatin1Char(',')).toStdString();
}

TEST_F(TrigModesBatchTest, TapAllOffersOnceForSeveralTappedPermanents)
{
    startGame();
    Server_Card *watch = place(players[0], "Test Tap Watch", ZoneNames::TABLE);
    ASSERT_NE(watch, nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Elf", ZoneNames::TABLE), nullptr);
    resolveSpell(players[0], "Test Tap All");
    EXPECT_EQ(offersNamed(players[0], "Test Tap Watch"), 1)
        << "two permanents tapped in one command are one TapAll offer";
}

TEST_F(TrigModesBatchTest, UntapAllOffersOnceForSeveralUntappedPermanents)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Untap Watch", ZoneNames::TABLE), nullptr);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *elf = place(players[0], "Test Elf", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(elf, nullptr);
    ASSERT_EQ(tapCmd(players[0], bear, true), Response::RespOk);
    ASSERT_EQ(tapCmd(players[0], elf, true), Response::RespOk);
    resolveSpell(players[0], "Test Untap All");
    EXPECT_EQ(offersNamed(players[0], "Test Untap Watch"), 1)
        << "two permanents untapped in one command are one UntapAll offer";
}

TEST_F(TrigModesBatchTest, SacrificedOnceOffersOnceForSeveralSacrificedPermanents)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Sac Watch", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Elf", ZoneNames::TABLE), nullptr);
    resolveSpell(players[0], "Test Sac All");
    EXPECT_EQ(offersNamed(players[0], "Test Sac Watch"), 1)
        << "two permanents sacrificed in one command are one SacrificedOnce offer; seen: "
        << offersSummary(players).toStdString();
}

TEST_F(TrigModesBatchTest, LifeLostAllOffersOnceAndSumsTheLifeLost)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Life Watch", ZoneNames::TABLE), nullptr);
    const int before = players[0]->getLifeTotal();
    resolveSpell(players[0], "Test Lose Life");
    EXPECT_EQ(players[0]->getLifeTotal(), 39) << "the caster lost 1 too";
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
    ASSERT_EQ(offersNamed(players[0], "Test Life Watch"), 1)
        << "both opponents losing life in one command are one LifeLostAll offer; seen: "
        << offersSummary(players).toStdString();
    drainOffers(players[0]);
    // The two opponents lost 1 each (TriggerCount$Amount 2); the watcher's controller also lost 1.
    EXPECT_EQ(players[0]->getLifeTotal(), before - 1 + 2);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 1);
}

TEST_F(TrigModesBatchTest, CounterAddedAllOffersOnceAndSumsTheCounters)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Counter Watch", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Elf", ZoneNames::TABLE), nullptr);
    const int before = players[0]->getLifeTotal();
    resolveSpell(players[0], "Test Counter All");
    ASSERT_EQ(offersNamed(players[0], "Test Counter Watch"), 1)
        << "counters on two permanents in one command are one CounterAddedAll offer";
    drainOffers(players[0]);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 4) << "2 counters on each of 2 permanents";
}

TEST_F(TrigModesBatchTest, CounterTypeAddedAllReadsEveryCounterKindOnce)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Type Watch", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Elf", ZoneNames::TABLE), nullptr);
    const int before = players[0]->getLifeTotal();
    resolveSpell(players[0], "Test Counter All");
    ASSERT_EQ(offersNamed(players[0], "Test Type Watch"), 1);
    drainOffers(players[0]);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 4);
}

TEST_F(TrigModesBatchTest, MilledOffersPerCardWhileOnceAndAllOfferOnce)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Mill Watch", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Mill Once", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Mill All", ZoneNames::TABLE), nullptr);
    resolveSpell(players[0], "Test Mill Three");
    EXPECT_EQ(membersNamed(players[0], "Test Mill Watch"), 3) << "Milled is one offer per card";
    EXPECT_EQ(membersNamed(players[0], "Test Mill Once"), 1) << "MilledOnce is one offer per mill";
    EXPECT_EQ(membersNamed(players[0], "Test Mill All"), 1) << "MilledAll is one offer";
}

TEST_F(TrigModesBatchTest, AttackerBlockedOnceOffersOnceForSeveralBlockedAttackers)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Block Watch", ZoneNames::TABLE), nullptr);
    Server_Card *first = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = place(players[0], "Test Elf", ZoneNames::TABLE);
    Server_Card *blockerA = place(players[1], "Test Elf", ZoneNames::TABLE);
    Server_Card *blockerB = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(blockerA, nullptr);
    ASSERT_NE(blockerB, nullptr);
    game->setActivePhase(5); // declare attackers
    ASSERT_EQ(declareAttacker(players[0], first, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declareAttacker(players[0], second, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmStep(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(declareBlocker(players[1], blockerA, first), Response::RespOk);
    ASSERT_EQ(declareBlocker(players[1], blockerB, second), Response::RespOk);
    ASSERT_EQ(confirmStep(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    EXPECT_EQ(membersNamed(players[0], "Test Block Watch"), 1)
        << "two attackers blocked in one declaration are one AttackerBlockedOnce offer; seen: "
        << offersSummary(players).toStdString();
}

TEST_F(TrigModesBatchTest, BecomesTargetOnceOffersForATargetingSpell)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Target Watch", ZoneNames::TABLE), nullptr);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_NE(bolt, nullptr);
    ASSERT_EQ(arrowTo(players[1], bolt, players[0], bear), Response::RespOk);
    EXPECT_EQ(offersNamed(players[0], "Test Target Watch"), 1);
}

} // namespace
