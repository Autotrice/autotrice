/** @file train_t8_106_effect_that_carries_its_own_activated_abilitie_test.cpp
 *  @brief T8-106: Effect that carries its own activated abilities (`Abilities$` on an Effect: the effect object's
 *         own activated abilities, offered on the emblem card it makes in the command zone).
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Every blocking reason of the first face of @p text, the way the coverage dump collects them.
QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}

const char *kEmblemCarrier = "Name:Test Emblem Idol\nManaCost:2\nTypes:Artifact\n"
                             "A:AB$ Effect | Cost$ T | Duration$ Permanent | Abilities$ IdolPing "
                             "| SpellDescription$ Make an emblem with an ability.\n";

TEST(T8_106EffectAbilitiesSupport, CommandZoneActivatedAbilityIsCarried)
{
    EXPECT_EQ(faceReasons(QString::fromLatin1(kEmblemCarrier) +
                          "SVar:IdolPing:AB$ DealDamage | Cost$ 1 | ActivationZone$ Command "
                          "| ValidTgts$ Any | NumDmg$ 1\n"),
              QStringList{});
}

TEST(T8_106EffectAbilitiesSupport, ManaAbilityStaysManual)
{
    // A mana ability is offered by the mana path, not as an activated ability of the effect object.
    EXPECT_TRUE((faceReasons(QString::fromLatin1(kEmblemCarrier) +
                             "SVar:IdolPing:AB$ Mana | Cost$ 1 | ActivationZone$ Command | Produced$ C "
                             "| Amount$ 1\n"))
                    .contains(QStringLiteral("param:Effect.Abilities")));
}

TEST(T8_106EffectAbilitiesSupport, MissingSVarStaysManual)
{
    EXPECT_TRUE(faceReasons(QString::fromLatin1(kEmblemCarrier)).contains(QStringLiteral("param:Effect.Abilities")));
}

TEST(T8_106EffectAbilitiesSupport, NoCommandZoneStaysManual)
{
    // The effect object is in the command zone: an ability that can only be activated elsewhere is not carried.
    EXPECT_TRUE((faceReasons(QString::fromLatin1(kEmblemCarrier) +
                             "SVar:IdolPing:AB$ DealDamage | Cost$ 1 | ValidTgts$ Any | NumDmg$ 1\n"))
                    .contains(QStringLiteral("param:Effect.Abilities")));
}

TEST(T8_106EffectAbilitiesSupport, EndOfTurnEffectStaysManual)
{
    // Only a permanent or end-of-turn Effect carries the emblem card its abilities live on (T8-834).
    EXPECT_TRUE((faceReasons("Name:Test Short Idol\nManaCost:2\nTypes:Artifact\n"
                             "A:AB$ Effect | Cost$ T | Duration$ UntilYourNextTurn | Abilities$ IdolPing "
                             "| SpellDescription$ Short emblem.\n"
                             "SVar:IdolPing:AB$ DealDamage | Cost$ 1 | ActivationZone$ Command | ValidTgts$ Any "
                             "| NumDmg$ 1\n"))
                    .contains(QStringLiteral("param:Effect.Abilities")));
}

TEST(T8_106EffectAbilitiesSupport, StaticAbilityLineStaysManual)
{
    // `ST$` lines (PayUp, DiscordCast) are not activated-ability lines the server reads yet.
    EXPECT_TRUE((faceReasons(QString::fromLatin1(kEmblemCarrier) +
                             "SVar:IdolPing:ST$ ChangeZone | Cost$ 1 | Defined$ Self | Origin$ Command "
                             "| Destination$ Exile | ActivationZone$ Command\n"))
                    .contains(QStringLiteral("param:Effect.Abilities")));
}

TEST(T8_106EffectAbilitiesSupport, RememberedDefinedIsCarriedWhenTheEffectKeepsCards)
{
    // Guardian Angel's shape: the carried ability reads the cards the Effect remembered.
    EXPECT_EQ(faceReasons(QStringLiteral(
                  "Name:Test Emblem Angel\nManaCost:2\nTypes:Artifact\n"
                  "A:AB$ Effect | Cost$ T | Duration$ Permanent | ValidTgts$ Creature | RememberObjects$ Targeted "
                  "| Abilities$ AngelShield | SpellDescription$ Make an emblem.\n"
                  "SVar:AngelShield:AB$ DealDamage | Cost$ 1 | ActivationZone$ Command | Defined$ Remembered "
                  "| NumDmg$ 1\n")),
              QStringList{});
}

TEST(T8_106EffectAbilitiesSupport, RememberedDefinedWithoutKeepingCardsStaysManual)
{
    EXPECT_TRUE((faceReasons(QString::fromLatin1(kEmblemCarrier) +
                             "SVar:IdolPing:AB$ DealDamage | Cost$ 1 | ActivationZone$ Command "
                             "| Defined$ Remembered | NumDmg$ 1\n"))
                    .contains(QStringLiteral("param:Effect.Abilities")));
}

TEST(T8_106EffectAbilitiesSupport, ImprintCardsDoesNotCountAsKeepingCards)
{
    // The imprinted set is not mirrored onto the effect object's card, so a `Defined$ Remembered` read of it stays
    // manual even though the link imprints.
    EXPECT_TRUE(
        faceReasons(
            QStringLiteral("Name:Test Emblem Imprint\nManaCost:2\nTypes:Artifact\n"
                           "A:AB$ Effect | Cost$ T | Duration$ Permanent | ValidTgts$ Creature "
                           "| ImprintCards$ Targeted | Abilities$ AngelShield | SpellDescription$ Make an emblem.\n"
                           "SVar:AngelShield:AB$ DealDamage | Cost$ 1 | ActivationZone$ Command "
                           "| Defined$ Remembered | NumDmg$ 1\n"))
            .contains(QStringLiteral("param:Effect.Abilities")));
}

class QuietRng : public RNG_Abstract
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"idol", "Name:Test Emblem Idol\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ Effect | Duration$ Permanent | Abilities$ IdolPing | SpellDescription$ Make an emblem.\n"
             "SVar:IdolPing:AB$ DealDamage | Cost$ 1 | ActivationZone$ Command | ValidTgts$ Player | NumDmg$ 1\n"},
    {"angel", "Name:Test Emblem Angel\nManaCost:2\nTypes:Sorcery\n"
              "A:SP$ Effect | Duration$ Permanent | ValidTgts$ Creature | RememberObjects$ Targeted "
              "| Abilities$ AngelShield | SpellDescription$ Make an emblem.\n"
              "SVar:AngelShield:AB$ DealDamage | Cost$ 1 | ActivationZone$ Command | Defined$ Remembered "
              "| NumDmg$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Emblem Idol", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Emblem Angel", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrainT8106EffectThatCarriesItsOwnActivatedAbilitieTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode aimPlayer(Server_Player *player, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        cmd.set_target_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode aimCard(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Moves @p card from @p from to @p to (both zone names of @p player).
    static Response::ResponseCode moveTo(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        const Response::ResponseCode code = player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0);
        ges.sendToGame(player->getGame());
        return code;
    }

    /// Command_QueryCardSupport for @p card by id and name, as players[0].
    static Response_CardSupport query(Server_Player *player, Server_Card *card)
    {
        Command_QueryCardSupport cmd;
        cmd.set_card_name(card->getName().toStdString());
        cmd.set_card_id(static_cast<uint32_t>(card->getId()));
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdQueryCardSupport(cmd, rc), Response::RespOk);
        Response_CardSupport answer;
        if (auto *re = dynamic_cast<Response_CardSupport *>(rc.getResponseExtension())) {
            answer = *re;
        }
        return answer;
    }
};

TEST_F(TrainT8106EffectThatCarriesItsOwnActivatedAbilitieTest, EmblemCarriesAndActivatesTheAbility)
{
    startGame(true); // Commander rules: the effect object's card lives in the command zone
    Server_Card *spell = put(players[0], "Test Emblem Idol", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The Effect is permanent: its emblem card sits in the command zone and carries the ability.
    Server_CardZone *command = zone(players[0], ZoneNames::COMMAND);
    ASSERT_NE(command, nullptr);
    Server_Card *emblem = nullptr;
    for (Server_Card *card : command->getCards()) {
        emblem = card;
    }
    ASSERT_NE(emblem, nullptr);
    const QList<GrantedActivatedAbility> granted = grantedAbilitiesOf(game, server.library, emblem);
    ASSERT_EQ(granted.size(), 1);
    EXPECT_EQ(granted[0].svar, QStringLiteral("IdolPing"));
    // A re-read gives the same key: what a reconnecting client sees.
    EXPECT_EQ(grantedAbilitiesOf(game, server.library, emblem)[0].key, granted[0].key);

    Command_ActivateAbility cmd;
    cmd.set_card_id(emblem->getId());
    cmd.set_zone(ZoneNames::COMMAND);
    cmd.set_ability_key(granted[0].key.toStdString());
    ResponseContainer rc(0);
    GameEventStorage activateGes;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, activateGes), Response::RespOk);
    Server_Card *abilityToken = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedAbility() && card->getOfferedTriggerSource() == emblem) {
            abilityToken = card;
        }
    }
    ASSERT_NE(abilityToken, nullptr);
    ASSERT_EQ(aimPlayer(players[0], abilityToken, players[1]), Response::RespOk);
    // It resolves: the token is the effect object's own ability, run like any other.
    const int lifeBefore = players[1]->getLifeTotal();
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], abilityToken, resolveGes), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), lifeBefore - 1);
    // One unit: undo takes the damage back.
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), lifeBefore);
}

TEST_F(TrainT8106EffectThatCarriesItsOwnActivatedAbilitieTest, RememberedCardsAreReadByTheCarriedAbility)
{
    startGame(true);
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Test Emblem Angel", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aimCard(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Server_Card *emblem = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::COMMAND)->getCards()) {
        emblem = card;
    }
    ASSERT_NE(emblem, nullptr);
    const QList<GrantedActivatedAbility> granted = grantedAbilitiesOf(game, server.library, emblem);
    ASSERT_EQ(granted.size(), 1);
    EXPECT_EQ(granted[0].svar, QStringLiteral("AngelShield"));

    Command_ActivateAbility cmd;
    cmd.set_card_id(emblem->getId());
    cmd.set_zone(ZoneNames::COMMAND);
    cmd.set_ability_key(granted[0].key.toStdString());
    ResponseContainer rc(0);
    GameEventStorage activateGes;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, activateGes), Response::RespOk);
    Server_Card *abilityToken = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedAbility() && card->getOfferedTriggerSource() == emblem) {
            abilityToken = card;
        }
    }
    ASSERT_NE(abilityToken, nullptr);
    // `Defined$ Remembered` in the carried ability reads the card the Effect remembered.
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], abilityToken, resolveGes), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(TrainT8106EffectThatCarriesItsOwnActivatedAbilitieTest, WithoutACommandZoneTheAbilitiesAreRefusedNotDropped)
{
    startGame(false); // an ordinary game: no command zone (Server_Player::setupZones)
    ASSERT_EQ(zone(players[0], ZoneNames::COMMAND), nullptr);
    Server_Card *spell = put(players[0], "Test Emblem Idol", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges); // the Effect handler refuses: there is nowhere the ability could live
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(TrainT8106EffectThatCarriesItsOwnActivatedAbilitieTest, TheClientQueryListsTheCommandZoneAbility)
{
    startGame(true);
    Server_Card *spell = put(players[0], "Test Emblem Idol", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Server_Card *emblem = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::COMMAND)->getCards()) {
        emblem = card;
    }
    ASSERT_NE(emblem, nullptr);
    const Response_CardSupport answer = query(players[0], emblem);
    bool listed = false;
    for (const Response_CardSupport::Ability &ability : answer.abilities()) {
        if (!ability.ability_key().empty() && ability.zone() == ZoneNames::COMMAND) {
            listed = true;
        }
    }
    EXPECT_TRUE(listed) << answer.summary();
}

TEST_F(TrainT8106EffectThatCarriesItsOwnActivatedAbilitieTest, UndoOfTheEffectResolveTakesTheEmblemBack)
{
    startGame(true);
    Server_Card *spell = put(players[0], "Test Emblem Idol", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_FALSE(zone(players[0], ZoneNames::COMMAND)->getCards().isEmpty());
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::COMMAND)->getCards().isEmpty());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(TrainT8106EffectThatCarriesItsOwnActivatedAbilitieTest, TheAbilitySurvivesItsSourceLeavingTheGraveyard)
{
    startGame(true);
    Server_Card *spell = put(players[0], "Test Emblem Idol", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Server_Card *emblem = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::COMMAND)->getCards()) {
        emblem = card;
    }
    ASSERT_NE(emblem, nullptr);
    Server_Card *source = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        if (card->getName() == QStringLiteral("Test Emblem Idol")) {
            source = card;
        }
    }
    ASSERT_NE(source, nullptr);
    // The effect follows its card by object, not by where it was when it resolved.
    ASSERT_EQ(moveTo(players[0], source, ZoneNames::GRAVE, ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(grantedAbilitiesOf(game, server.library, emblem).size(), 1);
}

} // namespace
