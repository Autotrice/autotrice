/** @file token_etb_test.cpp
 *  @brief TOKEN-ETB: tokens a resolving effect creates offer the enters triggers of every watcher, as a card put onto
 *         the battlefield by hand does. Uses real Forge scripts read from FORGE_CARDSFOLDER (skipped when unset).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_combat.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/rules/script_support.h>


namespace
{

// The RNG hook is the engine's global one (libcockatrice_rng): RNG_Abstract *rng = nullptr; is pointed at the
// fixed LowestRng below in the fixture's SetUp.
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // TOKEN-GATE: an activation condition on a Token ability is measured by the activation check.
    {"gatekeeper", "Name:Test Gatekeeper\nManaCost:1\nTypes:Artifact\n"
                   "A:AB$ Token | Cost$ T | TokenScript$ tok_goblin | IsPresent$ Creature.YouCtrl | "
                   "SpellDescription$ Create a Goblin if you control a creature.\n"},
    {"strict gate", "Name:Test Strict Gate\nManaCost:1\nTypes:Artifact\n"
                    "A:AB$ Token | Cost$ T | TokenScript$ tok_goblin | IsPresent$ Creature.YouCtrl | "
                    "PresentCompare$ GE2 | SpellDescription$ Create a Goblin if you control two creatures.\n"},
    // IMPRINT-TOKENS: the made token is kept on the source where the next link reads it.
    {"imprinter", "Name:Test Imprinter\nManaCost:1\nTypes:Artifact\n"
                  "A:AB$ Token | Cost$ T | TokenScript$ tok_goblin | ImprintTokens$ True | SubAbility$ DBCounter\n"
                  "SVar:DBCounter:DB$ PutCounter | Defined$ Imprinted | CounterType$ P1P1 | CounterNum$ 2\n"},
    // IMPRINT-TOKENS: a reflexive trigger (an ImmediateTrigger offer) resolves without a pause, so a link reading the
    // tokens the Token link imprints can't be planned: the resolve is refused instead of reading none of them.
    {"quick imprinter", "Name:Test Quick Imprinter\nManaCost:1\nTypes:Artifact\n"
                        "A:AB$ ImmediateTrigger | Cost$ T | Execute$ DBToken\n"
                        "SVar:DBToken:DB$ Token | TokenScript$ tok_goblin | ImprintTokens$ True | SubAbility$ DBCounter\n"
                        "SVar:DBCounter:DB$ PutCounter | Defined$ Imprinted | CounterType$ P1P1 | CounterNum$ 2\n"},
    // IMPRINT-TOKENS: the same inside a RepeatEach pass, which is planned without a pause too.
    {"each imprinter", "Name:Test Each Imprinter\nManaCost:1\nTypes:Artifact\n"
                       "A:AB$ RepeatEach | Cost$ T | RepeatPlayers$ Player | RepeatSubAbility$ DBToken\n"
                       "SVar:DBToken:DB$ Token | TokenScript$ tok_goblin | ImprintTokens$ True | SubAbility$ DBCounter\n"
                       "SVar:DBCounter:DB$ PutCounter | Defined$ Imprinted | CounterType$ P1P1 | CounterNum$ 2\n"},
};

/// The real script of @p file ("a/aerid_konstrari.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealCards[] = {"a/aerid_konstrari.txt", "r/reckless_fireweaver.txt", "s/soul_warden.txt",
                            "r/raise_the_alarm.txt", "a/adeline_resplendent_cathar.txt"};
const char *kRealNames[] = {"Aerid Konstrari", "Reckless Fireweaver", "Soul Warden", "Raise the Alarm",
                            "Adeline, Resplendent Cathar"};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : kRealNames) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Gatekeeper", "Test Strict Gate", "Test Imprinter", "Test Quick Imprinter",
                             "Test Each Imprinter"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TokenEtbTest : public ::testing::Test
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
        server.library.addTokenScript("tok_goblin", "Name:Goblin\nManaCost:no cost\nTypes:Creature Goblin\nPT:1/1\n");
        if (!realScript(kRealCards[0]).isEmpty()) {
            for (const char *file : kRealCards) {
                server.library.addScript(file, realScript(file));
            }
            for (const char *token : {"rg_a_heartwood", "w_1_1_soldier", "w_1_1_human"}) {
                server.library.addTokenScript(token, realScript(QStringLiteral("../tokenscripts/%1.txt").arg(token)));
            }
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
                          .startingLifeTotal = 20,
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to outside any command (offers nothing).
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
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

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    /// Draws @p name into @p player's hand and casts it by moving it to the stack.
    Response::ResponseCode cast(Server_Player *player, const QString &name)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK) : Response::RespNameNotFound;
    }

    /// A client's Command_ResolveCard of @p card, through the command handler that offers triggers.
    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode activate(Server_Player *player, const Server_Card *card, int index)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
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

    static QList<Server_Card *> tokensNamed(Server_Player *player, const QString &name)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getDestroyOnZoneChange() && card->getName() == name) {
                result.append(card);
            }
        }
        return result;
    }

    /// Whether the last refusal was the Imprinted reader the pending token imprint can't serve.
    bool refusedForImprintedTokens() const
    {
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
            if (gap.api == QLatin1String("PutCounter") && gap.detail.contains(QStringLiteral("imprints"))) {
                return true;
            }
        }
        return false;
    }

    static constexpr int kDeclareAttackers = 5;
};

#define NEED_FORGE()                                                                                                   \
    if (realScript(kRealCards[0]).isEmpty()) {                                                                         \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(TokenEtbTest, AnActivatedAbilitysArtifactTokenOffersArtifactEntersTriggers)
{
    NEED_FORGE();
    startGame();
    Server_Card *aerid = place(players[0], "Aerid Konstrari", ZoneNames::TABLE);
    Server_Card *fireweaver = place(players[0], "Reckless Fireweaver", ZoneNames::TABLE);
    place(players[0], "Soul Warden", ZoneNames::TABLE);           // the Heartwood is not a creature
    place(players[1], "Reckless Fireweaver", ZoneNames::TABLE);   // not an artifact its controller controls
    ASSERT_NE(aerid, nullptr);
    ASSERT_NE(fireweaver, nullptr);
    ASSERT_EQ(activate(players[0], aerid, 0), Response::RespOk);
    Server_Card *ability = stackTop(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
    ASSERT_EQ(tokensNamed(players[0], "Heartwood").size(), 1);

    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1) << "Reckless Fireweaver, for the Heartwood";
    EXPECT_EQ(mine.first()->getName(), fireweaver->getName());
    EXPECT_TRUE(offers(players[1]).isEmpty());

    const int lifeBefore = players[1]->getLifeTotal();
    ASSERT_EQ(resolve(players[0], mine.first()), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), lifeBefore - 1);
}

TEST_F(TokenEtbTest, ASpellsCreatureTokensOfferEveryonesCreatureEntersTriggers)
{
    NEED_FORGE();
    startGame();
    place(players[0], "Soul Warden", ZoneNames::TABLE);
    place(players[1], "Soul Warden", ZoneNames::TABLE);
    place(players[0], "Reckless Fireweaver", ZoneNames::TABLE); // Soldiers are not artifacts
    ASSERT_EQ(cast(players[0], "Raise the Alarm"), Response::RespOk);
    Server_Card *spell = stackTop(players[0]);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(tokensNamed(players[0], "Soldier Token").size() + tokensNamed(players[0], "Soldier").size(), 2);
    // The same trigger for both Soldiers is one offer that counts two, and each resolve uses up one.
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 2) << "one Soul Warden trigger per Soldier";
    ASSERT_EQ(offers(players[1]).size(), 1);
    EXPECT_EQ(offers(players[1]).first()->getOfferCount(), 2) << "another creature enters, whoever controls it";

    const int lifeBefore = players[0]->getLifeTotal();
    ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore + 1);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 1);
    ASSERT_EQ(resolve(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore + 2);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TokenEtbTest, UndoingTheResolveWithdrawsTheTokensOffers)
{
    NEED_FORGE();
    startGame();
    place(players[0], "Soul Warden", ZoneNames::TABLE);
    ASSERT_EQ(cast(players[0], "Raise the Alarm"), Response::RespOk);
    ASSERT_EQ(resolve(players[0], stackTop(players[0])), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(offers(players[0]).first()->getOfferCount(), 2) << "one Soul Warden trigger per Soldier";
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TokenEtbTest, TokensEnteringAttackingOfferEntersButNotAttackTriggers)
{
    NEED_FORGE();
    startGame();
    place(players[0], "Adeline, Resplendent Cathar", ZoneNames::TABLE);
    place(players[0], "Soul Warden", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(bear->getId());
        cmd.set_defender_player_id(players[1]->getPlayerId());
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
    }
    {
        GameCommand command;
        command.MutableExtension(Command_ConfirmCombat::ext)->set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }
    const QList<Server_Card *> adeline = offers(players[0]);
    ASSERT_EQ(adeline.size(), 1) << "Adeline: whenever you attack";
    ASSERT_EQ(resolve(players[0], adeline.first()), Response::RespOk);
    int entered = 0;
    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        entered += attack.enteredAttacking ? 1 : 0;
    }
    ASSERT_EQ(entered, 1) << "one Human for the one opponent";
    const QList<Server_Card *> after = offers(players[0]);
    ASSERT_EQ(after.size(), 1) << "Soul Warden for the Human; no attack trigger for a token put onto the battlefield attacking";
    EXPECT_EQ(after.first()->getName(), QString("Soul Warden"));
}

TEST_F(TokenEtbTest, AnActivationConditionOnATokenAbilityIsMeasured)
{
    startGame();
    Server_Card *gate = place(players[0], "Test Gatekeeper", ZoneNames::TABLE);
    ASSERT_NE(gate, nullptr);
    EXPECT_NE(activate(players[0], gate, 0), Response::RespOk) << "no creature yet";
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(activate(players[0], gate, 0), Response::RespOk);
    Server_Card *ability = stackTop(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
    EXPECT_EQ(tokensNamed(players[0], "Goblin").size(), 1);
}

TEST_F(TokenEtbTest, AnActivationConditionWithACompareCountsTheBoard)
{
    startGame();
    Server_Card *gate = place(players[0], "Test Strict Gate", ZoneNames::TABLE);
    ASSERT_NE(gate, nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    EXPECT_NE(activate(players[0], gate, 0), Response::RespOk) << "one creature is fewer than two";
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(activate(players[0], gate, 0), Response::RespOk);
    ASSERT_EQ(resolve(players[0], stackTop(players[0])), Response::RespOk);
    EXPECT_EQ(tokensNamed(players[0], "Goblin").size(), 1);
}

TEST_F(TokenEtbTest, ImprintedTokensAreReadByTheNextLinkAndUndoRemovesThem)
{
    startGame();
    Server_Card *imprinter = place(players[0], "Test Imprinter", ZoneNames::TABLE);
    ASSERT_NE(imprinter, nullptr);
    ASSERT_EQ(activate(players[0], imprinter, 0), Response::RespOk);
    ASSERT_EQ(resolve(players[0], stackTop(players[0])), Response::RespOk);
    const QList<Server_Card *> goblins = tokensNamed(players[0], "Goblin");
    ASSERT_EQ(goblins.size(), 1);
    EXPECT_EQ(goblins.first()->getCounter(goblins.first()->counterIdForType("+1/+1")), 2)
        << "the next link read Defined$ Imprinted";
    EXPECT_EQ(imprinter->getImprintedCards(), QList<Server_Card *>{goblins.first()});

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_TRUE(tokensNamed(players[0], "Goblin").isEmpty());
    EXPECT_TRUE(imprinter->getImprintedCards().isEmpty());
}

TEST_F(TokenEtbTest, AnImprintedTokenReadInAReflexiveTriggerStaysManual)
{
    startGame();
    Server_Card *imprinter = place(players[0], "Test Quick Imprinter", ZoneNames::TABLE);
    ASSERT_NE(imprinter, nullptr);
    ASSERT_EQ(activate(players[0], imprinter, 0), Response::RespOk);
    ASSERT_EQ(resolve(players[0], stackTop(players[0])), Response::RespOk); // the ImmediateTrigger makes its offer
    Server_Card *offer = nullptr;
    for (Server_Card *card : offers(players[0])) {
        if (card->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    EXPECT_NE(resolve(players[0], offer), Response::RespOk)
        << "the imprinted token can't be read before the Token step runs";
    EXPECT_TRUE(tokensNamed(players[0], "Goblin").isEmpty());
    EXPECT_TRUE(imprinter->getImprintedCards().isEmpty());
    EXPECT_TRUE(refusedForImprintedTokens()) << "the reader was refused for reading the imprinted tokens";
}

TEST_F(TokenEtbTest, AnImprintedTokenReadInARepeatEachPassStaysManual)
{
    startGame();
    Server_Card *imprinter = place(players[0], "Test Each Imprinter", ZoneNames::TABLE);
    ASSERT_NE(imprinter, nullptr);
    ASSERT_EQ(activate(players[0], imprinter, 0), Response::RespOk);
    EXPECT_NE(resolve(players[0], stackTop(players[0])), Response::RespOk)
        << "a RepeatEach pass is planned without a pause, so the imprinted token can't be read";
    EXPECT_TRUE(tokensNamed(players[0], "Goblin").isEmpty());
    EXPECT_TRUE(imprinter->getImprintedCards().isEmpty());
    EXPECT_TRUE(refusedForImprintedTokens()) << "the reader was refused for reading the imprinted tokens";
}

TEST_F(TokenEtbTest, AutomationOffOffersNothing)
{
    NEED_FORGE();
    startGame(false);
    place(players[0], "Soul Warden", ZoneNames::TABLE);
    place(players[1], "Soul Warden", ZoneNames::TABLE);
    ASSERT_EQ(cast(players[0], "Raise the Alarm"), Response::RespOk);
    Server_Card *spell = stackTop(players[0]);
    ASSERT_NE(spell, nullptr);
    resolve(players[0], spell); // nothing is automated: a refusal or a no-op, never tokens or offers
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

} // namespace
