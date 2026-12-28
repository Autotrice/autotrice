/** @file t8_125_extra_turn_with_a_delayed_trigger_at_test.cpp
 *  @brief Tests for AddTurn with ExtraTurnDelayedTrigger$ + ExtraTurnDelayedTriggerExecute$ (t8-125):
 *         support checks, invalid shape refusal, lose-at-end-step delayed trigger, inline Execute$,
 *         Static$ True upkeep delayed trigger (normal and cleave sharing one SVar, self-exile),
 *         CantBeActivated ValidSA$ Activated.PowerUp during that extra turn, and undo before the turn starts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <QPointer>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

namespace
{

constexpr int kUpkeepPhase = 1;
constexpr int kEndPhase = 10;

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class CapturingUserInterface : public Server_AbstractUserInterface
{
public:
    CapturingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::GAME_END_EFFECT) {
                    gameEndNotices.append(QString::fromStdString(notice.card_name()));
                }
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QStringList gameEndNotices;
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

const char *const kInstantLoseScript =
    "Name:Test Final\n"
    "ManaCost:R R\n"
    "Types:Instant\n"
    "A:SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | ExtraTurnDelayedTriggerExecute$ TrigLose | "
    "SpellDescription$ Take an extra turn after this one. At the beginning of that turn's end step, you lose the "
    "game.\n"
    "SVar:DBDelTrig:ThisTurn$ True | Mode$ Phase | Phase$ End of Turn | TriggerDescription$ At the beginning of that "
    "turn's end step, you lose the game.\n"
    "SVar:TrigLose:DB$ LosesGame | Defined$ You\n";

const char *const kSorceryLoseScript =
    "Name:Test Last Chance\n"
    "ManaCost:R R\n"
    "Types:Sorcery\n"
    "A:SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | ExtraTurnDelayedTriggerExecute$ TrigLose | "
    "SpellDescription$ Take an extra turn after this one. At the beginning of that turn's end step, you lose the "
    "game.\n"
    "SVar:DBDelTrig:ThisTurn$ True | Mode$ Phase | Phase$ End of Turn | TriggerDescription$ At the beginning of that "
    "turn's end step, you lose the game.\n"
    "SVar:TrigLose:DB$ LosesGame | Defined$ You\n";

const char *const kInlineExecuteScript =
    "Name:Test Oath\n"
    "ManaCost:R R\n"
    "Types:Sorcery\n"
    "A:SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | ExtraTurnDelayedTriggerExecute$ TrigLose | "
    "SpellDescription$ Take an extra turn after this one. At the beginning of that turn's end step, you lose the "
    "game.\n"
    "SVar:DBDelTrig:ThisTurn$ True | Mode$ Phase | Phase$ End of Turn | Execute$ TrigLose | TriggerDescription$ At "
    "the beginning of that turn's end step, you lose the game.\n"
    "SVar:TrigLose:DB$ LosesGame | Defined$ You\n";

const char *const kPumpThenTurnScript =
    "Name:Test Glory\n"
    "ManaCost:1 R W\n"
    "Types:Instant\n"
    "A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | KW$ Indestructible | Duration$ Permanent | SubAbility$ DBAddTurn | "
    "SpellDescription$ Creatures you control gain indestructible.\n"
    "SVar:DBAddTurn:DB$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | "
    "ExtraTurnDelayedTriggerExecute$ TrigLose | SpellDescription$ Take an extra turn after this one. At the beginning "
    "of that turn's end step, you lose the game.\n"
    "SVar:DBDelTrig:ThisTurn$ True | Mode$ Phase | Phase$ End of Turn | TriggerDescription$ At the beginning of that "
    "turn's end step, you lose the game.\n"
    "SVar:TrigLose:DB$ LosesGame | Defined$ You\n";

const char *const kCleaveGambitScript =
    "Name:Test Gambit\n"
    "ManaCost:1 R R\n"
    "Types:Sorcery\n"
    "A:SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | ExtraTurnDelayedTriggerExecute$ TrigEffect | "
    "SubAbility$ DBExile | SpellDescription$ Take an extra turn after this one. [At the beginning of that turn's end "
    "step, you lose the game.]\n"
    "SVar:DBDelTrig:ThisTurn$ True | Static$ True | Mode$ Phase | Phase$ Upkeep | TriggerDescription$ During that "
    "turn, damage can't be prevented.\n"
    "SVar:TrigEffect:DB$ Effect | Defined$ You | StaticAbilities$ STCantPrevent | Triggers$ EndLose\n"
    "SVar:STCantPrevent:Mode$ CantPreventDamage | Description$ Damage can't be prevented.\n"
    "SVar:EndLose:Mode$ Phase | Phase$ End of Turn | Execute$ TrigLose | TriggerDescription$ At the beginning of that "
    "turn's end step, you lose the game.\n"
    "SVar:TrigLose:DB$ LosesGame | Defined$ You\n"
    "A:SP$ AddTurn | Cost$ 4 U U R | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | "
    "ExtraTurnDelayedTriggerExecute$ TrigEffect2 | PrecostDesc$ Cleave | CostDesc$ {4}{U}{U}{R} | NonBasicSpell$ True "
    "| SubAbility$ DBExile | SpellDescription$ (Cleave)\n"
    "SVar:TrigEffect2:DB$ Effect | Defined$ You | StaticAbilities$ STCantPrevent\n"
    "SVar:DBExile:DB$ ChangeZone | Origin$ Stack | Destination$ Exile | SpellDescription$ Exile CARDNAME.\n";

const char *const kNormalOnlyGambitScript =
    "Name:Test Gambit Normal\n"
    "ManaCost:1 R R\n"
    "Types:Sorcery\n"
    "A:SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | ExtraTurnDelayedTriggerExecute$ TrigEffect | "
    "SubAbility$ DBExile | SpellDescription$ Take an extra turn after this one. At the beginning of that turn's end "
    "step, you lose the game.\n"
    "SVar:DBDelTrig:ThisTurn$ True | Static$ True | Mode$ Phase | Phase$ Upkeep | TriggerDescription$ During that "
    "turn, damage can't be prevented.\n"
    "SVar:TrigEffect:DB$ Effect | Defined$ You | StaticAbilities$ STCantPrevent | Triggers$ EndLose\n"
    "SVar:STCantPrevent:Mode$ CantPreventDamage | Description$ Damage can't be prevented.\n"
    "SVar:EndLose:Mode$ Phase | Phase$ End of Turn | Execute$ TrigLose | TriggerDescription$ At the beginning of that "
    "turn's end step, you lose the game.\n"
    "SVar:TrigLose:DB$ LosesGame | Defined$ You\n"
    "SVar:DBExile:DB$ ChangeZone | Origin$ Stack | Destination$ Exile | SpellDescription$ Exile CARDNAME.\n";

const char *const kCleaveOnlyGambitScript =
    "Name:Test Gambit Cleave\n"
    "ManaCost:4 U U R\n"
    "Types:Sorcery\n"
    "A:SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | ExtraTurnDelayedTriggerExecute$ TrigEffect2 | "
    "SubAbility$ DBExile | SpellDescription$ (Cleave)\n"
    "SVar:DBDelTrig:ThisTurn$ True | Static$ True | Mode$ Phase | Phase$ Upkeep | TriggerDescription$ During that "
    "turn, damage can't be prevented.\n"
    "SVar:STCantPrevent:Mode$ CantPreventDamage | Description$ Damage can't be prevented.\n"
    "SVar:TrigEffect2:DB$ Effect | Defined$ You | StaticAbilities$ STCantPrevent\n"
    "SVar:DBExile:DB$ ChangeZone | Origin$ Stack | Destination$ Exile | SpellDescription$ Exile CARDNAME.\n";

const char *const kPowerUpTurnScript =
    "Name:Test PowerUp\n"
    "ManaCost:2 U U\n"
    "Types:Legendary Creature Human Villain\n"
    "PT:4/5\n"
    "K:Flying\n"
    "A:AB$ PutCounter | Cost$ 5 U U U | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | PowerUp$ True | "
    "SubAbility$ DBAddTurn | SpellDescription$ Put a +1/+1 counter on CARDNAME. Take an extra turn after this one. "
    "During that turn, power-up abilities can't be activated.\n"
    "SVar:DBAddTurn:DB$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | ExtraTurnDelayedTriggerExecute$ "
    "TrigEffect\n"
    "SVar:DBDelTrig:ThisTurn$ True | Static$ True | Mode$ Phase | Phase$ Upkeep | TriggerDescription$ During that "
    "turn, power-up abilities can't be activated.\n"
    "SVar:TrigEffect:DB$ Effect | Defined$ You | StaticAbilities$ STCantPowerUp\n"
    "SVar:STCantPowerUp:Mode$ CantBeActivated | ValidCard$ Card | ValidSA$ Activated.PowerUp | Description$ Power-up "
    "abilities can't be activated.\n";

const char *const kNormalAbilityScript =
    "Name:Test Normal\n"
    "ManaCost:1 G\n"
    "Types:Creature Bear\n"
    "PT:2/2\n"
    "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | SpellDescription$ You gain 1 life.\n";

const char *kScripts[][2] = {
    {"Test Final", kInstantLoseScript},
    {"Test Last Chance", kSorceryLoseScript},
    {"Test Oath", kInlineExecuteScript},
    {"Test Glory", kPumpThenTurnScript},
    {"Test Gambit", kCleaveGambitScript},
    {"Test Gambit Normal", kNormalOnlyGambitScript},
    {"Test Gambit Cleave", kCleaveOnlyGambitScript},
    {"Test PowerUp", kPowerUpTurnScript},
    {"Test Normal", kNormalAbilityScript},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &entry : kScripts) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(entry[0], "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ExtraTurnDelayedTriggerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    CapturingUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &entry : kScripts) {
            server.library.addScript(entry[0], entry[1]);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new CapturingUserInterface(&server, users[i]);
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

    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "missing card " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Server_Card *activate(Server_Player *player, Server_Card *card, unsigned abilityIndex = 0)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_ability_index(abilityIndex);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk) << refusedReason(ges).toStdString();
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        return stack && !stack->getCards().isEmpty() ? stack->getCards().last() : nullptr;
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString refusedReason(const GameEventStorage &ges)
    {
        QStringList out;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                out.append(
                    QStringLiteral("[%1] %2: %3")
                        .arg(int(notice.notice_type()))
                        .arg(QString::fromStdString(notice.card_name()), QString::fromStdString(notice.reason())));
            }
        }
        return out.join(QStringLiteral(" | "));
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static bool confirmAndCheckGameEnd(Server_Player *caster, GameEventStorage &trigGes, const QString &cardName)
    {
        const Event_PromptRequest ask = requestOf(trigGes);
        if (!ask.has_prompt() || ask.prompt().kind() != ServerInfo_Prompt::CONFIRM) {
            ADD_FAILURE() << "expected CONFIRM prompt for LosesGame, got " << refusedReason(trigGes).toStdString();
            return false;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(ask.prompt().prompt_id());
        cmd.add_option(1); // keep playing (records GAME_END_EFFECT without conceding)
        ResponseContainer rc(0);
        GameEventStorage done;
        EXPECT_EQ(caster->cmdPromptResponse(cmd, rc, done), Response::RespOk);
        return hasGameEndNotice(done, cardName);
    }

    static bool hasGameEndNotice(const GameEventStorage &ges, const QString &cardName)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::GAME_END_EFFECT &&
                    QString::fromStdString(notice.card_name()) == cardName) {
                    return true;
                }
            }
        }
        return false;
    }

    static QList<Server_Card *> stackOffers(Server_Player *player)
    {
        QList<Server_Card *> out;
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        for (Server_Card *card : stack ? stack->getCards() : QList<Server_Card *>()) {
            if (card->isOfferedTrigger()) {
                out.append(card);
            }
        }
        return out;
    }
};

} // namespace

TEST_F(ExtraTurnDelayedTriggerTest, AllSixTargetShapesSupported)
{
    for (const auto &entry : kScripts) {
        const rules::CardFace face = rules::CardScript::parse(QString::fromLatin1(entry[1])).faces[0];
        const rules::FaceSupport support = rules::checkSupport(face);
        ASSERT_FALSE(support.abilities.isEmpty()) << entry[0];
        for (const rules::AbilitySupport &ability : support.abilities) {
            EXPECT_TRUE(ability.supported)
                << entry[0] << " " << ability.source.toStdString() << ": " << ability.reasons.join(", ").toStdString();
        }
    }
}

TEST_F(ExtraTurnDelayedTriggerTest, InvalidShapesStayRefused)
{
    const auto reasonsFor = [](const char *script) {
        const rules::CardFace face = rules::CardScript::parse(QString::fromLatin1(script)).faces[0];
        const rules::FaceSupport support = rules::checkSupport(face);
        return support.abilities.isEmpty() ? QStringList{"none"} : support.abilities[0].reasons;
    };

    // Missing trigger SVar
    EXPECT_TRUE(reasonsFor("Name:Bad1\nManaCost:R\nTypes:Instant\n"
                           "A:SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ Missing\n")
                    .contains("param:AddTurn.ExtraTurnDelayedTrigger"));
    // Missing ThisTurn$ True
    EXPECT_TRUE(reasonsFor("Name:Bad2\nManaCost:R\nTypes:Instant\n"
                           "A:SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | "
                           "ExtraTurnDelayedTriggerExecute$ TrigLose\n"
                           "SVar:DBDelTrig:Mode$ Phase | Phase$ End of Turn\n"
                           "SVar:TrigLose:DB$ LosesGame | Defined$ You\n")
                    .contains("param:AddTurn.ExtraTurnDelayedTrigger"));
    // Mismatched inline Execute$ vs ExtraTurnDelayedTriggerExecute$
    EXPECT_TRUE(reasonsFor("Name:Bad3\nManaCost:R\nTypes:Instant\n"
                           "A:SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | "
                           "ExtraTurnDelayedTriggerExecute$ TrigA\n"
                           "SVar:DBDelTrig:ThisTurn$ True | Mode$ Phase | Phase$ End of Turn | Execute$ TrigB\n"
                           "SVar:TrigA:DB$ LosesGame | Defined$ You\n"
                           "SVar:TrigB:DB$ LosesGame | Defined$ You\n")
                    .contains("param:AddTurn.ExtraTurnDelayedTriggerExecute"));
    // Non-Phase trigger mode
    EXPECT_TRUE(reasonsFor("Name:Bad4\nManaCost:R\nTypes:Instant\n"
                           "A:SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | "
                           "ExtraTurnDelayedTriggerExecute$ TrigLose\n"
                           "SVar:DBDelTrig:ThisTurn$ True | Mode$ SpellCast\n"
                           "SVar:TrigLose:DB$ LosesGame | Defined$ You\n")
                    .contains("param:AddTurn.ExtraTurnDelayedTrigger"));
    // Extra unknown delayed-only key
    EXPECT_TRUE(reasonsFor("Name:Bad5\nManaCost:R\nTypes:Instant\n"
                           "A:SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | "
                           "ExtraTurnDelayedTriggerExecute$ TrigLose\n"
                           "SVar:DBDelTrig:ThisTurn$ True | Mode$ Phase | Phase$ End of Turn | RememberObjects$ Self\n"
                           "SVar:TrigLose:DB$ LosesGame | Defined$ You\n")
                    .contains("param:AddTurn.ExtraTurnDelayedTrigger"));
    // Execute$ without trigger
    EXPECT_TRUE(reasonsFor("Name:Bad6\nManaCost:R\nTypes:Instant\n"
                           "A:SP$ AddTurn | NumTurns$ 1 | ExtraTurnDelayedTriggerExecute$ TrigLose\n"
                           "SVar:TrigLose:DB$ LosesGame | Defined$ You\n")
                    .contains("param:AddTurn.ExtraTurnDelayedTriggerExecute"));
    // SkipTurn does not accept ExtraTurnDelayedTrigger$
    EXPECT_FALSE(reasonsFor("Name:Bad7\nManaCost:R\nTypes:Instant\n"
                            "A:SP$ SkipTurn | NumTurns$ 1 | ExtraTurnDelayedTrigger$ DBDelTrig | "
                            "ExtraTurnDelayedTriggerExecute$ TrigLose\n"
                            "SVar:DBDelTrig:ThisTurn$ True | Mode$ Phase | Phase$ End of Turn\n"
                            "SVar:TrigLose:DB$ LosesGame | Defined$ You\n")
                     .isEmpty());
}

TEST_F(ExtraTurnDelayedTriggerTest, FinalFortuneLosesAtEndOfExtraTurn)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    GameEventStorage ges;

    ASSERT_EQ(resolve(caster, put(caster, "Test Final", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getExtraTurnQueue(), QList<int>{first});

    // End step of the current turn must NOT fire the extra turn's delayed trigger.
    game->setActivePhase(kEndPhase);
    EXPECT_TRUE(stackOffers(caster).isEmpty());

    // Start the extra turn.
    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), first);
    EXPECT_TRUE(game->getExtraTurnQueue().isEmpty());

    // End step of the extra turn offers the delayed trigger.
    game->setActivePhase(kEndPhase);
    const QList<Server_Card *> offers = stackOffers(caster);
    ASSERT_EQ(offers.size(), 1);
    EXPECT_EQ(offers.first()->getName(), QStringLiteral("Test Final"));

    // Resolving the delayed trigger posts the GAME_END_EFFECT notice for LosesGame.
    GameEventStorage trigGes;
    ASSERT_EQ(resolve(caster, offers.first(), trigGes), Response::RespOk) << refusedReason(trigGes).toStdString();
    EXPECT_TRUE(confirmAndCheckGameEnd(caster, trigGes, QStringLiteral("Test Final")));
}

TEST_F(ExtraTurnDelayedTriggerTest, WarriorsOathInlineExecuteLosesAtEndOfExtraTurn)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    GameEventStorage ges;

    ASSERT_EQ(resolve(caster, put(caster, "Test Oath", ZoneNames::STACK), ges), Response::RespOk);
    game->nextTurn();
    game->setActivePhase(kEndPhase);
    const QList<Server_Card *> offers = stackOffers(caster);
    ASSERT_EQ(offers.size(), 1);
    EXPECT_EQ(offers.first()->getName(), QStringLiteral("Test Oath"));

    GameEventStorage trigGes;
    ASSERT_EQ(resolve(caster, offers.first(), trigGes), Response::RespOk) << refusedReason(trigGes).toStdString();
    EXPECT_TRUE(confirmAndCheckGameEnd(caster, trigGes, QStringLiteral("Test Oath")));
}

TEST_F(ExtraTurnDelayedTriggerTest, ChanceForGloryGrantsIndestructibleAndLosesAtEndOfExtraTurn)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    put(caster, "Test Normal", ZoneNames::TABLE);
    GameEventStorage ges;

    ASSERT_EQ(resolve(caster, put(caster, "Test Glory", ZoneNames::STACK), ges), Response::RespOk);
    game->nextTurn();
    game->setActivePhase(kEndPhase);
    const QList<Server_Card *> offers = stackOffers(caster);
    ASSERT_EQ(offers.size(), 1);
    EXPECT_EQ(offers.first()->getName(), QStringLiteral("Test Glory"));

    GameEventStorage trigGes;
    ASSERT_EQ(resolve(caster, offers.first(), trigGes), Response::RespOk) << refusedReason(trigGes).toStdString();
    EXPECT_TRUE(confirmAndCheckGameEnd(caster, trigGes, QStringLiteral("Test Glory")));
}

TEST_F(ExtraTurnDelayedTriggerTest, AlchemistsGambitNormalExilesSelfAndRunsUpkeepAndEndStep)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    GameEventStorage ges;

    Server_Card *gambit = put(caster, "Test Gambit Normal", ZoneNames::STACK);
    ASSERT_EQ(resolve(caster, gambit, ges), Response::RespOk) << refusedReason(ges).toStdString();
    // DBExile moved the spell to exile; the delayed trigger must still find its source there.
    EXPECT_EQ(gambit->getZone()->getName(), QLatin1String(ZoneNames::EXILE));

    game->nextTurn();
    // Upkeep runs the Static$ True delayed trigger without putting anything on the stack.
    game->setActivePhase(kUpkeepPhase);
    EXPECT_TRUE(stackOffers(caster).isEmpty())
        << "upkeep offer remained: " << stackOffers(caster).first()->getAnnotation().toStdString();

    bool hasCantPrevent = false;
    bool hasEndLose = false;
    for (const EffectStatic &effect : game->getEffectStatics()) {
        if (effect.statics.contains(QStringLiteral("STCantPrevent"))) {
            hasCantPrevent = true;
        }
        if (effect.triggers.contains(QStringLiteral("EndLose"))) {
            hasEndLose = true;
        }
    }
    EXPECT_TRUE(hasCantPrevent);
    EXPECT_TRUE(hasEndLose);

    // End step offers EndLose, which posts GAME_END_EFFECT when resolved.
    game->setActivePhase(kEndPhase);
    const QList<Server_Card *> offers = stackOffers(caster);
    ASSERT_EQ(offers.size(), 1);
    EXPECT_EQ(offers.first()->getName(), QStringLiteral("Test Gambit Normal"));
    GameEventStorage trigGes;
    ASSERT_EQ(resolve(caster, offers.first(), trigGes), Response::RespOk) << refusedReason(trigGes).toStdString();
    EXPECT_TRUE(confirmAndCheckGameEnd(caster, trigGes, QStringLiteral("Test Gambit Normal")));
}

TEST_F(ExtraTurnDelayedTriggerTest, AlchemistsGambitCleaveSharesTriggerSvarWithoutLosing)
{
    const rules::CardFace gambitFace = rules::CardScript::parse(QString::fromLatin1(kCleaveGambitScript)).faces[0];
    const QString shared = gambitFace.svars.value(QStringLiteral("DBDelTrig"));
    const rules::EffectStaticSpec normalSpec = rules::EffectStaticSpec::parse(
        rules::ScriptAbility::parse(gambitFace.svars.value(QStringLiteral("TrigEffect"))), gambitFace.svars);
    const rules::EffectStaticSpec cleaveSpec = rules::EffectStaticSpec::parse(
        rules::ScriptAbility::parse(gambitFace.svars.value(QStringLiteral("TrigEffect2"))), gambitFace.svars);
    EXPECT_TRUE(normalSpec.supported()) << normalSpec.reasons.join(", ").toStdString();
    EXPECT_TRUE(cleaveSpec.supported()) << cleaveSpec.reasons.join(", ").toStdString();
    EXPECT_EQ(rules::extraTurnDelayedTriggerLine(shared, QStringLiteral("TrigEffect")).param(QStringLiteral("Execute")),
              QStringLiteral("TrigEffect"));
    EXPECT_EQ(
        rules::extraTurnDelayedTriggerLine(shared, QStringLiteral("TrigEffect2")).param(QStringLiteral("Execute")),
        QStringLiteral("TrigEffect2"));

    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    GameEventStorage ges;

    ASSERT_EQ(resolve(caster, put(caster, "Test Gambit Cleave", ZoneNames::STACK), ges), Response::RespOk);
    game->nextTurn();
    game->setActivePhase(kUpkeepPhase);

    bool hasCantPrevent = false;
    bool hasEndLose = false;
    for (const EffectStatic &effect : game->getEffectStatics()) {
        if (effect.statics.contains(QStringLiteral("STCantPrevent"))) {
            hasCantPrevent = true;
        }
        if (effect.triggers.contains(QStringLiteral("EndLose"))) {
            hasEndLose = true;
        }
    }
    EXPECT_TRUE(hasCantPrevent) << "stack offers: " << stackOffers(caster).size()
                                << ", effects: " << game->getEffectStatics().size();
    if (!stackOffers(caster).isEmpty()) {
        GameEventStorage diag;
        const auto rc = resolve(caster, stackOffers(caster).first(), diag);
        ADD_FAILURE() << "leftover upkeep offer, manual resolve rc=" << int(rc)
                      << " notices=" << refusedReason(diag).toStdString();
    }
    EXPECT_FALSE(hasEndLose);

    game->setActivePhase(kEndPhase);
    EXPECT_TRUE(stackOffers(caster).isEmpty())
        << "unexpected offer: " << stackOffers(caster).first()->getAnnotation().toStdString();
}

TEST_F(ExtraTurnDelayedTriggerTest, PowerUpRestrictionAppliesOnlyDuringExtraTurn)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    Server_Card *powerUpCard = put(caster, "Test PowerUp", ZoneNames::TABLE);
    Server_Card *normalCard = put(caster, "Test Normal", ZoneNames::TABLE);

    const rules::CardFace *powerUpFace = server.library.find(QStringLiteral("Test PowerUp")).script->faces.constData();
    const rules::CardFace *normalFace = server.library.find(QStringLiteral("Test Normal")).script->faces.constData();
    const rules::ScriptAbility &powerUpAbility = powerUpFace->abilities[0];
    const rules::ScriptAbility &normalAbility = normalFace->abilities[0];

    // Before extra turn: power-up ability is allowed.
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, first, powerUpCard, &powerUpAbility).isEmpty());

    // Activate and resolve the power-up ability to queue the extra turn with its upkeep delayed trigger.
    Server_Card *offer = activate(caster, powerUpCard, 0);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, offer, ges), Response::RespOk);

    // Extra turn upkeep installs STCantPowerUp without using the stack.
    game->nextTurn();
    game->setActivePhase(kUpkeepPhase);
    EXPECT_FALSE(serverrules::activationRefusal(game, server.library, first, powerUpCard, &powerUpAbility).isEmpty())
        << "stack offers: " << stackOffers(caster).size() << ", effects: " << game->getEffectStatics().size()
        << (stackOffers(caster).isEmpty() ? ""
                                          : (" offer=" + stackOffers(caster).first()->getAnnotation().toStdString()));
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, first, normalCard, &normalAbility).isEmpty());

    // When the extra turn ends, STCantPowerUp expires and power-up abilities are allowed again.
    game->nextTurn();
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, first, powerUpCard, &powerUpAbility).isEmpty());
}

TEST_F(ExtraTurnDelayedTriggerTest, UndoBeforeExtraTurnCancelsTurnAndDelayedTrigger)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    GameEventStorage ges;

    ASSERT_EQ(resolve(caster, put(caster, "Test Final", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(undoResolve(caster), Response::RespOk);
    EXPECT_TRUE(game->getExtraTurnQueue().isEmpty());

    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), (first + 1) % 2);
    game->setActivePhase(kEndPhase);
    EXPECT_TRUE(stackOffers(caster).isEmpty());
}

TEST_F(ExtraTurnDelayedTriggerTest, CopiedExtraTurnSpellTokenStillFiresDelayedLoseTrigger)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    Server_CardZone *stack = caster->getZones().value(ZoneNames::STACK);
    ASSERT_NE(stack, nullptr);

    GameEventStorage makeGes;
    Server_Card *copy = caster->createTokenCard(stack, {QStringLiteral("Test Final"), QString()}, 0, 0, QString(),
                                                /*destroyOnZoneChange=*/true, makeGes);
    ASSERT_NE(copy, nullptr);
    const QPointer<Server_Card> copyPtr(copy);

    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(caster, copy, resolveGes), Response::RespOk) << refusedReason(resolveGes).toStdString();
    // Moving the spell copy off the stack retires the destroyOnZoneChange token.
    EXPECT_TRUE(stack->getCards().isEmpty());
    QCoreApplication::processEvents();
    // Token is either deleted or parked by SnapshotRegistry (no longer in any live zone).
    EXPECT_TRUE(copyPtr.isNull() || serverrules::findCardByObject(game, copyPtr.data()) == nullptr);
    ASSERT_EQ(game->getExtraTurnQueue(), QList<int>{first});

    // Extra turn still registers and fires the delayed lose-the-game trigger.
    game->nextTurn();
    EXPECT_EQ(game->getActivePlayer(), first);
    EXPECT_FALSE(serverrules::effectDescriptions(game, server.library).isEmpty());
    game->setActivePhase(kEndPhase);
    const QList<Server_Card *> offers = stackOffers(caster);
    ASSERT_EQ(offers.size(), 1);
    EXPECT_EQ(offers.first()->getName(), QStringLiteral("Test Final"));

    GameEventStorage trigGes;
    ASSERT_EQ(resolve(caster, offers.first(), trigGes), Response::RespOk) << refusedReason(trigGes).toStdString();
    EXPECT_TRUE(confirmAndCheckGameEnd(caster, trigGes, QStringLiteral("Test Final")));

    // Once resolved, the delayed trigger entry is pruned cleanly.
    game->nextTurn();
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(ExtraTurnDelayedTriggerTest, TokenCopyPowerUpLeavingBeforeExtraTurnStillRestrictsPowerUp)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = caster->getZones().value(ZoneNames::GRAVE);
    ASSERT_NE(table, nullptr);
    ASSERT_NE(grave, nullptr);

    // Create a destroyOnZoneChange token copy of Test PowerUp (as copy_permanent_handler creates token copies).
    GameEventStorage makeGes;
    Server_Card *token = caster->createTokenCard(table, {QStringLiteral("Test PowerUp"), QString()}, 0, 0, QString(),
                                                 /*destroyOnZoneChange=*/true, makeGes);
    ASSERT_NE(token, nullptr);
    token->setCopyOf(QStringLiteral("Test PowerUp"));
    const QPointer<Server_Card> tokenPtr(token);

    Server_Card *realPowerUp = put(caster, "Test PowerUp", ZoneNames::TABLE);
    Server_Card *normalCard = put(caster, "Test Normal", ZoneNames::TABLE);
    const rules::CardFace *powerUpFace = server.library.find(QStringLiteral("Test PowerUp")).script->faces.constData();
    const rules::CardFace *normalFace = server.library.find(QStringLiteral("Test Normal")).script->faces.constData();
    const rules::ScriptAbility &powerUpAbility = powerUpFace->abilities[0];
    const rules::ScriptAbility &normalAbility = normalFace->abilities[0];

    // Activate and resolve the token copy's Power-Up ability.
    Server_Card *offer = activate(caster, token, 0);
    ASSERT_NE(offer, nullptr);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(caster, offer, resolveGes), Response::RespOk) << refusedReason(resolveGes).toStdString();

    // Remove the token copy from the battlefield before the extra turn starts (retiring/deleting it).
    CardToMove move;
    move.set_card_id(token->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(caster->moveCard(moveGes, table, {&move}, grave, 0, 0), Response::RespOk);
    QCoreApplication::processEvents();
    EXPECT_TRUE(tokenPtr.isNull() || serverrules::findCardByObject(game, tokenPtr.data()) == nullptr);

    // Extra turn upkeep runs Static$ True without using the stack and enforces CantBeActivated.
    game->nextTurn();
    game->setActivePhase(kUpkeepPhase);
    EXPECT_TRUE(stackOffers(caster).isEmpty());
    EXPECT_FALSE(serverrules::activationRefusal(game, server.library, first, realPowerUp, &powerUpAbility).isEmpty());
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, first, normalCard, &normalAbility).isEmpty());
    EXPECT_FALSE(serverrules::effectDescriptions(game, server.library).isEmpty());

    // When the extra turn ends, the detached EndOfTurn effect expires cleanly.
    game->nextTurn();
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, first, realPowerUp, &powerUpAbility).isEmpty());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(ExtraTurnDelayedTriggerTest, CopiedAlchemistsGambitTokenStillRunsUpkeepAndEndStep)
{
    startGame();
    const int first = game->getActivePlayer();
    Server_Player *caster = players[first];
    Server_CardZone *stack = caster->getZones().value(ZoneNames::STACK);
    ASSERT_NE(stack, nullptr);

    GameEventStorage makeGes;
    Server_Card *copy = caster->createTokenCard(stack, {QStringLiteral("Test Gambit Normal"), QString()}, 0, 0,
                                                QString(), /*destroyOnZoneChange=*/true, makeGes);
    ASSERT_NE(copy, nullptr);
    const QPointer<Server_Card> copyPtr(copy);

    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(caster, copy, resolveGes), Response::RespOk) << refusedReason(resolveGes).toStdString();
    // DBExile moves the spell copy off the stack, retiring the destroyOnZoneChange token.
    EXPECT_TRUE(stack->getCards().isEmpty());
    QCoreApplication::processEvents();
    EXPECT_TRUE(copyPtr.isNull() || serverrules::findCardByObject(game, copyPtr.data()) == nullptr);

    // Extra turn upkeep runs Static$ True TrigEffect and installs the detached child DB$ Effect.
    game->nextTurn();
    game->setActivePhase(kUpkeepPhase);
    EXPECT_TRUE(stackOffers(caster).isEmpty());

    bool hasCantPrevent = false;
    bool hasEndLose = false;
    for (const EffectStatic &effect : game->getEffectStatics()) {
        if (effect.statics.contains(QStringLiteral("STCantPrevent"))) {
            hasCantPrevent = true;
        }
        if (effect.triggers.contains(QStringLiteral("EndLose"))) {
            hasEndLose = true;
        }
    }
    EXPECT_TRUE(hasCantPrevent);
    EXPECT_TRUE(hasEndLose);
    EXPECT_FALSE(serverrules::effectDescriptions(game, server.library).isEmpty());

    // End step offers EndLose, which resolves to LosesGame.
    game->setActivePhase(kEndPhase);
    const QList<Server_Card *> offers = stackOffers(caster);
    ASSERT_EQ(offers.size(), 1);
    EXPECT_EQ(offers.first()->getName(), QStringLiteral("Test Gambit Normal"));
    GameEventStorage trigGes;
    ASSERT_EQ(resolve(caster, offers.first(), trigGes), Response::RespOk) << refusedReason(trigGes).toStdString();
    EXPECT_TRUE(confirmAndCheckGameEnd(caster, trigGes, QStringLiteral("Test Gambit Normal")));

    // Effects expire cleanly when the extra turn ends.
    game->nextTurn();
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}
