/** @file t8_338_effect_memory_remembered_and_imprinted_produc_p4_test.cpp
 *  @brief TRAIN-T8-338-EFFECT-MEMORY-REMEMBERED-AND-IMPRINTED-PRODUC-P4: Focused slice tests
 *         Uses made-up scripts only.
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
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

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
    // The Discard link remembers the cards it discarded; the reflexive trigger carries them into its own
    // memory, where its Execute$ chain reads them as `Remembered`.
    {"exploder", "Name:Test Exploder\n"
                 "ManaCost:2 R\n"
                 "Types:Sorcery\n"
                 "A:SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ Hand | RememberDiscarded$ True | "
                 "SubAbility$ DBImm\n"
                 "SVar:DBImm:DB$ ImmediateTrigger | RememberDiscarded$ True | Execute$ TrigBack\n"
                 "SVar:TrigBack:DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Hand\n"},
    // The investigating player is remembered for the later links of the same resolve.
    {"prober", "Name:Test Prober\n"
               "ManaCost:U\n"
               "Types:Sorcery\n"
               "A:SP$ Investigate | RememberInvestigatingPlayers$ True | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | Defined$ Remembered | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Exploder", "main");
    deck.addCard("Test Prober", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8338EffectMemoryRememberedAndImprintedProducP4Test : public ::testing::Test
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
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n"
                                                       "Oracle:{2}, Sacrifice this artifact: Draw a card.\n");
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
    }

    static Server_CardZone *zone(Server_Player *player, const QString &name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the topmost @p name of the deck to @p destZoneName (the deck index is its card id there).
    static Server_Card *moveFromDeck(Server_Player *player, const QString &name, const QString &destZoneName)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *dest = zone(player, destZoneName);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, dest->getCards().size(), 0), Response::RespOk);
                return dest->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_Card *castFromHand(Server_Player *player, Server_Card *card)
    {
        const QString name = card->getName();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        for (Server_Card *c : stack->getCards()) {
            if (c->getName() == name && !c->isOfferedTrigger()) {
                return c;
            }
        }
        return nullptr;
    }

    static Server_Card *reflexiveOnStack(Server_Player *player)
    {
        for (Server_Card *c : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
                return c;
            }
        }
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

    /// The reason the resolver logged for a refused resolve (empty when it ran).
    static QString refusalReason(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (!event.HasExtension(Event_GameLogNotice::ext)) {
                continue;
            }
            const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(notice.reason());
            }
        }
        return {};
    }
};

TEST_F(T8338EffectMemoryRememberedAndImprintedProducP4Test, SupportCheckAcceptsRememberDiscarded)
{
    const auto reasons = [](const char *line, const QMap<QString, QString> &svars) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, &svars);
    };
    const QString key = QStringLiteral("param:ImmediateTrigger.RememberDiscarded");
    const QMap<QString, QString> reads{{"Go", "DB$ ChangeZone | Defined$ Remembered | Destination$ Hand"}};
    EXPECT_FALSE(reasons("DB$ ImmediateTrigger | Execute$ Go | RememberDiscarded$ True", reads).contains(key));
    // The chain never reads the carried cards: nothing to carry is fine.
    EXPECT_FALSE(reasons("DB$ ImmediateTrigger | Execute$ Go | RememberDiscarded$ True", {}).contains(key));
    // A value that is not a flag stays manual.
    EXPECT_TRUE(
        reasons("DB$ ImmediateTrigger | Execute$ Go | RememberDiscarded$ Targeted", reads).contains(key));
}

TEST_F(T8338EffectMemoryRememberedAndImprintedProducP4Test, ReflexiveTriggerCarriesTheDiscardedCard)
{
    Server_Player *p0 = nullptr;
    startGame();
    p0 = players[0];
    Server_Card *exploder = moveFromDeck(p0, QStringLiteral("Test Exploder"), ZoneNames::HAND);
    Server_Card *bear = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::HAND);
    ASSERT_NE(exploder, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = castFromHand(p0, exploder);
    ASSERT_NE(spell, nullptr);

    GameEventStorage ges;
    ASSERT_EQ(resolve(p0, spell, ges), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::GRAVE));
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_TRUE(reflex->isRememberedKnown());
    ASSERT_EQ(reflex->getRememberedCards().size(), 1);
    EXPECT_EQ(reflex->getRememberedCards().first(), bear);

    // The reflexive chain reads the carried card as `Defined$ Remembered`: it returns it from the graveyard.
    GameEventStorage ges2;
    ASSERT_EQ(resolve(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::HAND));
}

TEST_F(T8338EffectMemoryRememberedAndImprintedProducP4Test, SupportCheckAcceptsRememberInvestigatingPlayers)
{
    const auto reasons = [](const char *line, const QMap<QString, QString> &svars) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, &svars);
    };
    const QString key = QStringLiteral("param:Investigate.RememberInvestigatingPlayers");
    const QMap<QString, QString> draws{{"Go", "DB$ Draw | Defined$ Remembered | NumCards$ 1"}};
    EXPECT_FALSE(
        reasons("DB$ Investigate | RememberInvestigatingPlayers$ True | SubAbility$ Go", draws).contains(key));
    // A value that is not a flag stays manual.
    EXPECT_TRUE(
        reasons("DB$ Investigate | RememberInvestigatingPlayers$ Targeted | SubAbility$ Go", draws).contains(key));
}

TEST_F(T8338EffectMemoryRememberedAndImprintedProducP4Test, InvestigateRemembersWhoInvestigated)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Card *prober = moveFromDeck(p0, QStringLiteral("Test Prober"), ZoneNames::HAND);
    ASSERT_NE(prober, nullptr);
    Server_Card *spell = castFromHand(p0, prober);
    ASSERT_NE(spell, nullptr);

    const int handBefore = p0->getZones().value(ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p0, spell, ges), Response::RespOk) << refusalReason(ges).toStdString();
    int clues = 0;
    for (const Server_Card *card : p0->getZones().value(ZoneNames::TABLE)->getCards()) {
        clues += card->getTokenScript() == QLatin1String("c_a_clue_draw") ? 1 : 0;
    }
    EXPECT_EQ(clues, 1);
    // The Draw link read `Defined$ Remembered` as the investigating player: one card drawn.
    EXPECT_EQ(p0->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

TEST_F(T8338EffectMemoryRememberedAndImprintedProducP4Test, SupportCheckAcceptsForgetOnCastWithAPlayerTarget)
{
    // Stalwart Realmwarden's shape: the effect is owned by the targeted opponent and is dropped when that player
    // casts a noncreature spell. The target is a player, not a remembered card set.
    const QString text = QStringLiteral(
        "Name:Test Warden\nManaCost:1 W\nTypes:Creature Human Soldier\nPT:2/2\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigEffect\n"
        "SVar:TrigEffect:DB$ Effect | StaticAbilities$ RaiseCost | ValidTgts$ Opponent | EffectOwner$ Targeted | "
        "ForgetOnCast$ Card.nonCreature+YouCtrl | Duration$ Permanent\n"
        "SVar:RaiseCost:Mode$ RaiseCost | Type$ Spell | ValidCard$ Card.nonCreature | Activator$ You | Amount$ 2\n");
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    ASSERT_FALSE(support.abilities.isEmpty());
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(",").toStdString();
    }
    // A card target still keeps the effect manual: the binding reads a controller, not a remembered card set.
    const QMap<QString, QString> svars{{"RaiseCost", "Mode$ RaiseCost | Type$ Spell | ValidCard$ Card.nonCreature | "
                                                     "Activator$ You | Amount$ 2"}};
    EXPECT_TRUE(rules::checkAbilityLink(
                    rules::ScriptAbility::parse(
                        "DB$ Effect | StaticAbilities$ RaiseCost | ValidTgts$ Creature | ForgetOnCast$ "
                        "Card.nonCreature+YouCtrl | Duration$ Permanent"),
                    false, &svars)
                    .contains(QStringLiteral("param:Effect.ForgetOnCast.shape")));
}

} // namespace
