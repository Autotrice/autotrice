/** @file cont_grants2_test.cpp
 *  @brief CONT-GRANTS-2: granted activated abilities with a sacrifice or discard cost, and AddSVar$ grants, on real
 *         Forge cards (FORGE_CARDSFOLDER).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script_library.h>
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

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Darkheart Sliver", "Hollowhead Sliver", "Darkheart Sliver", "Hollowhead Sliver"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ContGrants2Test : public ::testing::Test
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
        const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
        if (folder.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        for (const char *file : {"d/darkheart_sliver.txt", "h/hollowhead_sliver.txt", "a/aqueous_form.txt",
                                 "h/hard_cover.txt", "a/animal_boneyard.txt"}) {
            QFile f(folder + "/" + file);
            ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << "FORGE_CARDSFOLDER missing " << file;
            server.library.addScript(file, QString::fromUtf8(f.readAll()));
        }
        server.library.addScript("rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n");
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
                          .commanderRules = false,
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p player's battlefield, outside any command.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> deck = zone(player, from)->getCards();
            for (int i = 0; i < deck.size(); ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(QLatin1String(from) == QLatin1String(ZoneNames::DECK) ? i : deck[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                        if (!before.contains(card)) {
                            return card;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode setStops(Server_Player *player, quint32 mask)
    {
        GameCommand command;
        command.MutableExtension(Command_SetPhaseStops::ext)->set_phase_mask(mask);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    int stopCount(int who) const
    {
        return int(uis[who]->notices.count(int(Event_GameLogNotice::PHASE_STOP)));
    }

    int totalNotices() const
    {
        int total = 0;
        for (auto *ui : uis) {
            total += ui->notices.size();
        }
        return total;
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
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

static int lifeOf(Server_Player *player)
{
    for (const Server_Counter *c : player->getCounters()) {
        if (c->getName() == QLatin1String("life")) {
            return c->getCount();
        }
    }
    return -1;
}

/// The key Command_ActivateAbility.ability_key names for @p svar granted by @p grantor.
static std::string keyOf(const Server_Card *grantor, const char *svar)
{
    return QStringLiteral("G:%1:%2:%3")
        .arg(grantor->getZone()->getPlayer()->getPlayerId())
        .arg(grantor->getId())
        .arg(QLatin1String(svar))
        .toStdString();
}

class ContGrants2ActivateTest : public ContGrants2Test
{
protected:
    Response::ResponseCode activate(Server_Player *player,
                                    Server_Card *card,
                                    const std::string &key,
                                    bool payCost,
                                    Server_Card **token = nullptr)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_key(key);
        cmd.set_pay_cost(payCost);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (token) {
            *token = nullptr;
            for (Server_Card *c : zone(player, ZoneNames::STACK)->getCards()) {
                if (c->isOfferedAbility()) {
                    *token = c;
                }
            }
        }
        return code;
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *token)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode payCost(Server_Player *player, Server_Card *token)
    {
        Command_PayCost cmd;
        cmd.set_card_id(token->getId());
        GameEventStorage ges;
        ResponseContainer payRc(0);
        return player->cmdPayCost(cmd, payRc, ges);
    }

    Response::ResponseCode undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        GameEventStorage ges;
        ResponseContainer undoRc(0);
        return player->cmdUndoMana(cmd, undoRc, ges);
    }

    void toGrave(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::TABLE), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    QStringList vetoOf(const char *name)
    {
        const auto lookup = server.library.find(name);
        if (!lookup) {
            return {QStringLiteral("no script")};
        }
        const rules::FaceSupport check = rules::checkSupport(lookup.script->faces[lookup.face]);
        return check.vetoed ? check.vetoReasons : QStringList();
    }
};

TEST_F(ContGrants2ActivateTest, SacrificeDiscardAndHintGrantsNoLongerVeto)
{
    // Sac<1/CARDNAME>, T + Discard<1/Card>, T + Sac<1/Creature> with a chain SVar, an AI-hint AddSVar$ alone, and
    // AddAbility$ beside AddSVar$ naming the ability's own SubAbility$.
    for (const char *name :
         {"Darkheart Sliver", "Hollowhead Sliver", "Animal Boneyard", "Aqueous Form", "Hard Cover"}) {
        EXPECT_TRUE(vetoOf(name).isEmpty()) << name << ": " << vetoOf(name).join(",").toStdString();
    }
}

TEST_F(ContGrants2ActivateTest, GrantedSelfSacrificePaysResolvesAndUndoes)
{
    startGame();
    Server_Card *grantor = put(players[0], "Darkheart Sliver");
    Server_Card *other = put(players[0], "Hollowhead Sliver");
    ASSERT_NE(grantor, nullptr);
    ASSERT_NE(other, nullptr);
    const int otherId = other->getId();
    const int life = lifeOf(players[0]);
    Server_Card *token = nullptr;
    ASSERT_EQ(activate(players[0], other, keyOf(grantor, "GainLife"), true, &token), Response::RespOk);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(otherId), nullptr) << "the affected Sliver was sacrificed";
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getName(), "Hollowhead Sliver");
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(grantor->getId()), nullptr);
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
    Command_UndoResolve undo;
    GameEventStorage g2;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, g2), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(ContGrants2ActivateTest, UndoingTheSacrificePutsTheSliverBack)
{
    startGame();
    Server_Card *grantor = put(players[0], "Darkheart Sliver");
    Server_Card *other = put(players[0], "Hollowhead Sliver");
    ASSERT_NE(other, nullptr);
    Server_Card *token = nullptr;
    ASSERT_EQ(activate(players[0], other, keyOf(grantor, "GainLife"), true, &token), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    int slivers = 0;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        slivers += c->getName() == QLatin1String("Hollowhead Sliver") ? 1 : 0;
    }
    EXPECT_EQ(slivers, 1);
}

TEST_F(ContGrants2ActivateTest, GrantedDiscardCostAsksForTheCardAndDraws)
{
    startGame();
    Server_Card *grantor = put(players[0], "Hollowhead Sliver");
    Server_Card *other = put(players[0], "Darkheart Sliver");
    ASSERT_NE(other, nullptr);
    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(3);
    GameEventStorage drawn;
    ASSERT_EQ(players[0]->processGameCommand(draw, rc, drawn), Response::RespOk);
    const QList<Server_Card *> hand = zone(players[0], ZoneNames::HAND)->getCards();
    ASSERT_GE(hand.size(), 2) << "two cards to choose from, so the discard is asked for";
    Server_Card *discard = hand.first();
    const int discardId = discard->getId();
    const int handBefore = hand.size();
    Server_Card *token = nullptr;
    ASSERT_EQ(activate(players[0], other, keyOf(grantor, "Rummage"), false, &token), Response::RespOk);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getOfferedTriggerSource(), other);
    ASSERT_EQ(payCost(players[0], token), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the card to discard is asked for";
    GameEventStorage answer;
    ASSERT_EQ(players[0]->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(discardId)}, answer),
              Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore - 1);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(ContGrants2ActivateTest, GrantedSacrificeIsGoneWhenTheGrantorLeaves)
{
    startGame();
    Server_Card *grantor = put(players[0], "Darkheart Sliver");
    Server_Card *other = put(players[0], "Hollowhead Sliver");
    ASSERT_NE(other, nullptr);
    const std::string key = keyOf(grantor, "GainLife");
    toGrave(players[0], grantor);
    EXPECT_NE(activate(players[0], other, key, true), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(other->getId()), nullptr) << "a refusal sacrifices nothing";
}

TEST_F(ContGrants2ActivateTest, AutomationOffChangesNothing)
{
    startGame(false);
    Server_Card *grantor = put(players[0], "Darkheart Sliver");
    Server_Card *other = put(players[0], "Hollowhead Sliver");
    ASSERT_NE(other, nullptr);
    EXPECT_EQ(activate(players[0], other, keyOf(grantor, "GainLife"), true), Response::RespFunctionNotAllowed);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
}

} // namespace
