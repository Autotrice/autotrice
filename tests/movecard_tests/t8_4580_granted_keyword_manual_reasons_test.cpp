/** @file t8_4580_granted_keyword_manual_reasons_test.cpp
 *  @brief #4580 regressions: manual granted-keyword reasons stay support-only. Eldrazi Conscription still grants
 *         trample beside manual annihilator, Afterlife Insurance still draws, Captain Rex Nebula still animates,
 *         and Sensei Golden-Tail still makes its target a Samurai and grants bushido.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;

class GrantedKeywordManualReasonsTest : public ::testing::Test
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
    bool loaded[4] = {};

    bool addReal(const char *file)
    {
        const QString folder = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
        QFile f(folder + QLatin1Char('/') + QString::fromLatin1(file));
        if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
            return false;
        }
        server.library.addScript(QString::fromLatin1(file), QString::fromUtf8(f.readAll()));
        return true;
    }

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("test_bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:1/1\n");
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        loaded[0] = addReal("e/eldrazi_conscription.txt");
        loaded[1] = addReal("a/afterlife_insurance.txt");
        loaded[2] = addReal("c/captain_rex_nebula.txt");
        loaded[3] = addReal("s/sensei_golden_tail.txt");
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

    static std::string makeDeck()
    {
        DeckList deck;
        for (const char *name : {"Eldrazi Conscription", "Afterlife Insurance", "Captain Rex Nebula",
                                 "Sensei Golden-Tail", "Test Bear", "Test Bear", "Test Bear", "Test Bear"}) {
            deck.addCard(name, "main");
        }
        for (int i = 0; i < 20; ++i) {
            deck.addCard("Forest", "main");
        }
        return deck.writeToString_Native().toStdString();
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        if (name == QLatin1String("Test Bear")) {
                            moved->setPT(QStringLiteral("1/1"));
                        }
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer arrowRc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, arrowRc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer resolveRc(0);
        return player->cmdResolveCard(cmd, resolveRc, ges);
    }

    static Response::ResponseCode phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        ResponseContainer phaseRc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, phaseRc, ges);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static Server_Card *offeredTrigger(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static int count(Server_Player *player, const char *zoneName, const QString &name = {})
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += name.isEmpty() || card->getName() == name ? 1 : 0;
        }
        return n;
    }

    const rules::CardFace *faceOf(const QString &name)
    {
        const auto lookup = server.library.find(name);
        return lookup ? &lookup.script->faces[lookup.face] : nullptr;
    }
};

TEST_F(GrantedKeywordManualReasonsTest, EldraziConscriptionStillGrantsTrampleBesideManualAnnihilator)
{
    if (!loaded[0]) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const rules::CardFace *face = faceOf(QStringLiteral("Eldrazi Conscription"));
    ASSERT_NE(face, nullptr);
    const rules::FaceSupport support = rules::checkSupport(*face);
    EXPECT_TRUE(support.manualReasons.contains(QStringLiteral("granted-kw-manual:Annihilator")))
        << support.manualReasons.join(',').toStdString();
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(',').toStdString();

    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *aura = put(players[0], QStringLiteral("Eldrazi Conscription"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(aura->getId());
        attach.set_target_player_id(players[0]->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(bear->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdAttachCard(attach, rc, ges), Response::RespOk);
        game->recomputeStatics(ges);
    }
    EXPECT_EQ(bear->getPT(), QStringLiteral("11/11"));
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Trample")))
        << combatKeywordsOf(server.library, bear).join(',').toStdString();

    Server_Card *blocker = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_NE(blocker, nullptr);
    game->setActivePhase(kDeclareAttackers);
    {
        Command_DeclareAttacker declare;
        declare.set_card_id(bear->getId());
        declare.set_defender_player_id(players[1]->getPlayerId());
        declare.set_defender_card_id(-1);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
    }
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    game->setActivePhase(kDeclareBlockers);
    {
        Command_DeclareBlocker block;
        block.set_card_id(blocker->getId());
        block.set_attacker_player_id(players[0]->getPlayerId());
        block.set_attacker_card_id(bear->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, ges), Response::RespOk);
    }
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    {
        Command_DealCombatDamage deal;
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc, ges), Response::RespOk);
    }
    EXPECT_EQ(players[1]->getLifeTotal(), 30) << "lethal 1 to the blocker, the other 10 tramples over";
    EXPECT_EQ(blocker->getZone()->getName(), ZoneNames::GRAVE);
    EXPECT_EQ(bear->getDamage(), 1);
}

TEST_F(GrantedKeywordManualReasonsTest, AfterlifeInsuranceReportsManualAfterlifeAndStillDraws)
{
    if (!loaded[1]) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const rules::CardFace *face = faceOf(QStringLiteral("Afterlife Insurance"));
    ASSERT_NE(face, nullptr);
    const rules::FaceSupport support = rules::checkSupport(*face);
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(',').toStdString();
    EXPECT_TRUE(support.abilities[0].manualReasons.contains(QStringLiteral("pump-kw-manual:Afterlife")))
        << support.abilities[0].manualReasons.join(',').toStdString();

    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Afterlife Insurance"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = count(players[0], ZoneNames::HAND);
    const int deckBefore = count(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 1) << "the follow-up draw still runs";
    EXPECT_EQ(count(players[0], ZoneNames::DECK), deckBefore - 1);
    EXPECT_EQ(spell->getZone()->getName(), ZoneNames::GRAVE);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()).contains(QStringLiteral("Afterlife:1")))
        << game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()).join(',').toStdString();
}

TEST_F(GrantedKeywordManualReasonsTest, CaptainRexNebulaStillAnimatesItsTargetWithCrew)
{
    if (!loaded[2]) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const rules::CardFace *face = faceOf(QStringLiteral("Captain Rex Nebula"));
    ASSERT_NE(face, nullptr);
    const rules::FaceSupport support = rules::checkSupport(*face);
    ASSERT_FALSE(support.abilities.isEmpty());
    bool foundCrew = false;
    bool allSupported = true;
    for (const rules::AbilitySupport &ability : support.abilities) {
        allSupported = allSupported && ability.supported;
        foundCrew = foundCrew || ability.manualReasons.contains(QStringLiteral("granted-kw-manual:Crew"));
    }
    EXPECT_TRUE(allSupported);
    EXPECT_TRUE(foundCrew) << "the Crew:2 Animate reports its manual family";

    startGame();
    Server_Card *rex = put(players[0], QStringLiteral("Captain Rex Nebula"));
    Server_Card *target = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(rex, nullptr);
    ASSERT_NE(target, nullptr);
    ASSERT_EQ(phase(players[0], 4), Response::RespOk);
    Server_Card *offer = offeredTrigger(players[0]);
    ASSERT_NE(offer, nullptr) << "the beginning-of-combat trigger is offered";
    ASSERT_EQ(arrow(players[0], offer, target), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    const rules::CardFacts facts = serverrules::factsOf(server.library, target, true);
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Vehicle"))) << facts.types.join(',').toStdString();
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Artifact"))) << facts.types.join(',').toStdString();
    EXPECT_FALSE(facts.types.contains(QStringLiteral("Creature"))) << facts.types.join(',').toStdString();
    EXPECT_EQ(target->getPT(), QStringLiteral("2/2"));
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), target->getId()).contains(QStringLiteral("Crew:2")))
        << game->eotKeywordsOf(players[0]->getPlayerId(), target->getId()).join(',').toStdString();
}

TEST_F(GrantedKeywordManualReasonsTest, SenseiGoldenTailStillAnimatesItsTargetIntoASamurai)
{
    if (!loaded[3]) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const rules::CardFace *face = faceOf(QStringLiteral("Sensei Golden-Tail"));
    ASSERT_NE(face, nullptr);
    const rules::FaceSupport support = rules::checkSupport(*face);
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(',').toStdString();
    EXPECT_TRUE(support.abilities[0].manualReasons.contains(QStringLiteral("granted-kw-manual:Bushido")))
        << support.abilities[0].manualReasons.join(',').toStdString();

    startGame();
    Server_Card *sensei = put(players[0], QStringLiteral("Sensei Golden-Tail"));
    Server_Card *target = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(sensei, nullptr);
    ASSERT_NE(target, nullptr);
    {
        Command_ActivateAbility activate;
        activate.set_card_id(sensei->getId());
        activate.set_ability_index(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }
    Server_Card *ability = stackTop(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrow(players[0], ability, target), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    const rules::CardFacts facts = serverrules::factsOf(server.library, target, true);
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Samurai"))) << facts.types.join(',').toStdString();
    EXPECT_EQ(target->getCounter(target->counterIdForType(QStringLiteral("TRAINING"))), 1);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), target->getId()).contains(QStringLiteral("Bushido:1")))
        << game->eotKeywordsOf(players[0]->getPlayerId(), target->getId()).join(',').toStdString();
}

} // namespace
