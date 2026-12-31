/** @file issue_sweep_test.cpp
 *  @brief Server bugs from live play, reproduced from real Forge scripts (read from FORGE_CARDSFOLDER; skipped when
 * unset).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

/// The real script of @p file ("t/the_great_henge.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "The Great Henge", "Herd Heirloom", "Aerid Konstrari", "Soul Warden", "Reckless Fireweaver"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class IssueSweepTest : public ::testing::Test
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
        for (const QString &file :
             {QString("t/the_great_henge.txt"), QString("h/herd_heirloom.txt"), QString("a/aerid_konstrari.txt"),
              QString("s/soul_warden.txt"), QString("r/reckless_fireweaver.txt")}) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(file, text);
            }
        }
        const QString heartwood = realScript("../tokenscripts/rg_a_heartwood.txt");
        if (!heartwood.isEmpty()) {
            server.library.addTokenScript("rg_a_heartwood", heartwood);
        }
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    std::unique_ptr<GameEventStorage> last; ///< the events of the last send()

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        last = std::make_unique<GameEventStorage>();
        resolveFromUnder(player, command, *last);
        return player->processGameCommand(command, rc, *last);
    }

    /// The notices of type @p type among the events of the last send().
    QList<Event_GameLogNotice> noticesOf(Event_GameLogNotice::NoticeType type) const
    {
        QList<Event_GameLogNotice> out;
        if (!last) {
            return out;
        }
        for (const auto *item : last->getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                out.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
        return out;
    }

    /// A command that changes nothing on the board, so any notices in it come from the SBA pass.
    void say(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_GameSay::ext)->set_message("hi");
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    /// Like put(), but without a command, so the server does no SBA pass until the next command.
    Server_Card *putQuiet(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, zone(player, ZoneNames::TABLE), 0, 0),
                          Response::RespOk);
                for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in the library";
        return nullptr;
    }

    void setPt(Server_Player *player, Server_Card *card, const char *value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrPT);
        cmd->set_attr_value(value);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE);
    }

    void attach(Server_Player *owner, Server_Card *aura, Server_Card *target)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    /// Sets a named counter with a client's Command_SetCardCounter, so the server recomputes P/T afterwards.
    void counter(Server_Player *player, Server_Card *card, const char *type, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_type(type);
        cmd->set_counter_value(value);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    QList<SbaFinding> sbas()
    {
        return computeAdvisorySbas(game, server.library);
    }

    QList<SbaFinding> sbasOfKind(SbaFinding::Kind kind)
    {
        QList<SbaFinding> out;
        for (const SbaFinding &finding : sbas()) {
            if (finding.kind == kind) {
                out.append(finding);
            }
        }
        return out;
    }

    /// Answers the open prompt with @p options (empty: decline).
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }
};

class IssueSweepScenario : public IssueSweepTest
{
protected:
    QList<Server_Card *> offersOf(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }
    Response::ResponseCode resolveOffer(Server_Player *player, Server_Card *offer)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
        return send(player, command);
    }
    Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }
    int counterOf(Server_Card *card, const QString &type)
    {
        const int id = card->counterIdForType(type);
        return id < 0 ? 0 : card->getCounter(id);
    }
    QString refusalText() const
    {
        for (const auto *item : last->getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("t/the_great_henge.txt").isEmpty()) {                                                               \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(IssueSweepScenario, GreatHengePutsTheCounterOnTheEnteringCreature)
{
    NEED_SCRIPTS();
    put(players[0], "The Great Henge");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(offersOf(players[0]).size(), 1) << "the Henge's trigger is offered for the nontoken creature";
    Server_Card *offer = offersOf(players[0])[0];
    EXPECT_EQ(resolveOffer(players[0], offer), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(counterOf(bear, "P1P1"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

TEST_F(IssueSweepScenario, HerdHeirloomGrantsTrampleOrRefusesWholeAbility)
{
    NEED_SCRIPTS();
    Server_Card *heirloom = put(players[0], "Herd Heirloom");
    put(players[0], "Test Bear");
    // ANIMATE-TRIGGERS (#197) runs the Animate Triggers$ link, so the whole ability (trample and the granted
    // combat-damage trigger) is automated and the activation goes on the stack instead of being refused.
    EXPECT_EQ(activate(players[0], heirloom, 1), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(offersOf(players[0]).size(), 1);
    Response_CardSupport support;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, "Herd Heirloom", QString(), support));
    bool pumpListed = false;
    for (const auto &ability : support.abilities()) {
        if (!ability.is_mana_ability()) {
            pumpListed = true;
            EXPECT_TRUE(ability.automated()) << ability.reason();
        }
    }
    EXPECT_TRUE(pumpListed);
}

TEST_F(IssueSweepScenario, AeridActivationMakesAHeartwoodAndIsNotAManaAbility)
{
    NEED_SCRIPTS();
    Server_Card *aerid = put(players[0], "Aerid Konstrari");
    for (Server_Card *o : offersOf(players[0])) { // the enters trigger
        ASSERT_EQ(resolveOffer(players[0], o), Response::RespOk) << refusalText().toStdString();
    }
    const int before = countNamed(players[0], ZoneNames::TABLE, "Heartwood");
    ASSERT_EQ(activate(players[0], aerid, 0), Response::RespOk);
    ASSERT_EQ(offersOf(players[0]).size(), 1);
    EXPECT_EQ(resolveOffer(players[0], offersOf(players[0])[0]), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Heartwood"), before + 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Aerid Konstrari"), 1) << "no copy of Aerid";
    // "Then Aerid gets +X/+0, X the artifacts you control": X counts the Heartwood just made (webatrice #120).
    int artifacts = 0;
    for (Server_Card *each : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        artifacts += each->getName() == QLatin1String("Heartwood") ? 1 : 0;
    }
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().addPower, artifacts);
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, aerid->getId());
    Response_CardSupport support;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, "Aerid Konstrari", QString(), support));
    for (const auto &ability : support.abilities()) {
        EXPECT_FALSE(ability.is_mana_ability()) << "reminder text of the token is not Aerid's own mana ability";
    }
}

/// Live report (webatrice #120): the client puts an activated ability on the stack with Command_ActivateAbility and
/// then either resolves it (Command_ResolveCard) or, as the shared stack's Resolve did for a token named after a
/// permanent, plays it with Command_MoveCard stack -> table. Either way the ability runs: a Heartwood is made, the
/// source gets +X/+0 counting it, and nothing treats the ability as a permanent entering the battlefield.
class AeridLiveScenario : public IssueSweepScenario
{
protected:
    Server_Card *aerid = nullptr;
    Server_Card *abilityToken = nullptr;
    int heartwoodsBefore = 0;

    /// Soul Warden ("another creature enters") and Reckless Fireweaver ("an artifact you control enters") watch the
    /// battlefield; Aerid enters and its own offers are resolved, then its {6} ability is activated.
    void setUpActivation()
    {
        put(players[0], "Soul Warden");
        put(players[0], "Reckless Fireweaver");
        aerid = put(players[0], "Aerid Konstrari");
        ASSERT_NE(aerid, nullptr);
        for (int guard = 0; guard < 10 && !offersOf(players[0]).isEmpty(); ++guard) {
            Server_Card *offer = offersOf(players[0]).first();
            ASSERT_EQ(resolveOffer(players[0], offer), Response::RespOk) << refusalText().toStdString();
        }
        ASSERT_TRUE(offersOf(players[0]).isEmpty());
        heartwoodsBefore = countNamed(players[0], ZoneNames::TABLE, "Heartwood");
        ASSERT_EQ(activate(players[0], aerid, 0), Response::RespOk) << refusalText().toStdString();
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        ASSERT_EQ(stack.size(), 1) << "only the ability goes on the stack; nothing offers a trigger for it";
        abilityToken = stack.first();
        EXPECT_TRUE(abilityToken->isOfferedAbility());
    }

    void expectTheAbilityRan()
    {
        EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Aerid Konstrari"), 1) << "the ability is not a permanent";
        EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Heartwood"), heartwoodsBefore + 1);
        int artifacts = 0;
        for (Server_Card *each : zone(players[0], ZoneNames::TABLE)->getCards()) {
            artifacts += each->getName() == QLatin1String("Heartwood") ? 1 : 0;
        }
        ASSERT_EQ(game->getEotBuffs().size(), 1);
        EXPECT_EQ(game->getEotBuffs().first().addPower, artifacts);
        EXPECT_EQ(game->getEotBuffs().first().targetCardId, aerid->getId());
        // Nothing treats the ability as a creature entering. (Offers for tokens an effect makes, here Fireweaver's
        // for the Heartwood, are a separate gap: effect-made tokens do not offer enters triggers yet.)
        for (Server_Card *offer : offersOf(players[0])) {
            EXPECT_FALSE(offer->getName() == QLatin1String("Soul Warden")) << "a creature-enters trigger fired";
        }
        for (Server_Card *each : zone(players[0], ZoneNames::STACK)->getCards()) {
            EXPECT_FALSE(each->isOfferedAbility()) << "the ability left the stack";
        }
    }
};

TEST_F(AeridLiveScenario, ResolvingTheAbilityRunsItAndNothingEnters)
{
    NEED_SCRIPTS();
    setUpActivation();
    ASSERT_NE(abilityToken, nullptr);
    ASSERT_EQ(resolveOffer(players[0], abilityToken), Response::RespOk) << refusalText().toStdString();
    expectTheAbilityRan();
}

TEST_F(AeridLiveScenario, PlayingTheAbilityToTheBattlefieldResolvesItInstead)
{
    NEED_SCRIPTS();
    setUpActivation();
    ASSERT_NE(abilityToken, nullptr);
    move(players[0], abilityToken, ZoneNames::TABLE);
    expectTheAbilityRan();
}

TEST_F(AeridLiveScenario, MovingTheAbilityAwayDeclinesItAndOffersNothing)
{
    NEED_SCRIPTS();
    setUpActivation();
    ASSERT_NE(abilityToken, nullptr);
    move(players[0], abilityToken, ZoneNames::GRAVE);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Aerid Konstrari"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Heartwood"), heartwoodsBefore);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(IssueSweepScenario, AeridEntersAndDiesTriggersMakeHeartwoodTokens)
{
    NEED_SCRIPTS();
    Server_Card *aerid = put(players[0], "Aerid Konstrari");
    ASSERT_NE(aerid, nullptr);
    const QList<Server_Card *> etbOffers = offersOf(players[0]);
    ASSERT_EQ(etbOffers.size(), 1);
    ASSERT_EQ(resolveOffer(players[0], etbOffers[0]), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Heartwood"), 1);

    move(players[0], aerid, ZoneNames::GRAVE);
    const QList<Server_Card *> diesOffers = offersOf(players[0]);
    ASSERT_EQ(diesOffers.size(), 1);
    ASSERT_EQ(resolveOffer(players[0], diesOffers[0]), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Heartwood"), 2);
}

TEST_F(IssueSweepScenario, AeridActivationCreatesHeartwoodEvenWhenPumpCountUnknown)
{
    NEED_SCRIPTS();
    GameCommand tokenCmd;
    auto *tok = tokenCmd.MutableExtension(Command_CreateToken::ext);
    tok->set_zone(ZoneNames::TABLE);
    tok->set_card_name("Manual Artifact");
    tok->set_destroy_on_zone_change(true);
    tok->set_x(0);
    tok->set_y(1);
    ASSERT_EQ(send(players[0], tokenCmd), Response::RespOk);

    Server_Card *aerid = put(players[0], "Aerid Konstrari");
    ASSERT_NE(aerid, nullptr);
    for (Server_Card *offer : offersOf(players[0])) {
        ASSERT_EQ(resolveOffer(players[0], offer), Response::RespOk) << refusalText().toStdString();
    }
    const int before = countNamed(players[0], ZoneNames::TABLE, "Heartwood");
    ASSERT_EQ(activate(players[0], aerid, 0), Response::RespOk) << refusalText().toStdString();
    ASSERT_EQ(offersOf(players[0]).size(), 1);
    EXPECT_EQ(resolveOffer(players[0], offersOf(players[0])[0]), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Heartwood"), before + 1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    const QList<Event_GameLogNotice> partial = noticesOf(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_EQ(partial.size(), 1);
    EXPECT_TRUE(QString::fromStdString(partial.first().reason()).contains("Pump")) << partial.first().reason();
}

TEST_F(AeridLiveScenario, ManualHeartwoodCarriesArtifactTypesSoActivationComputesExactPump)
{
    NEED_SCRIPTS();
    setUpActivation();
    const int initialHeartwoods = heartwoodsBefore;
    // Create a Heartwood manually without sending types (as desktop Cockatrice does).
    GameCommand createCmd;
    auto *manualCmd = createCmd.MutableExtension(Command_CreateToken::ext);
    manualCmd->set_zone(ZoneNames::TABLE);
    manualCmd->set_card_name("Heartwood");
    manualCmd->set_color("m");
    manualCmd->set_destroy_on_zone_change(true);
    ASSERT_EQ(send(players[0], createCmd), Response::RespOk);
    heartwoodsBefore = countNamed(players[0], ZoneNames::TABLE, "Heartwood");
    ASSERT_EQ(heartwoodsBefore, initialHeartwoods + 1);

    ASSERT_NE(abilityToken, nullptr);
    ASSERT_EQ(resolveOffer(players[0], abilityToken), Response::RespOk) << refusalText().toStdString();
    expectTheAbilityRan();
    // All Heartwoods on table (including the manual one and the newly created one) count as artifacts cleanly.
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().addPower, heartwoodsBefore + 1);
    EXPECT_TRUE(noticesOf(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED).isEmpty());
}

} // namespace
