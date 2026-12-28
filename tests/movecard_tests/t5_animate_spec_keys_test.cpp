/** @file t5_animate_spec_keys_test.cpp
 *  @brief t5a-animate-spec-keys: every parameter reason of the Animate / Continuous-grant parsers names the API that
 *         emitted it, and RemoveTypes/RemoveKeywords/HiddenKeywords/CharacteristicDefining/AddPower are read.
 *         Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QMap>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{

// ---------------------------------------------------------------- parser helpers

QStringList animateReasons(const QString &line, const QMap<QString, QString> &svars = {})
{
    return AnimateSpec::parse(ScriptAbility::parse(line), svars).unsupported;
}

/// Every parameter reason names the API it came from: no bare `param:<key>` survives.
void expectNamedParams(const QStringList &reasons, const QString &api)
{
    for (const QString &reason : reasons) {
        if (!reason.startsWith(QLatin1String("param:"))) {
            continue;
        }
        EXPECT_TRUE(reason.startsWith(QLatin1String("param:") + api + QLatin1Char('.')))
            << reason.toStdString() << " does not name " << api.toStdString();
    }
}

// ---------------------------------------------------------------- server fixture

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
    {"shear",
     "Name:Test Type Shear\nManaCost:1 G\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | RemoveTypes$ Bear | "
     "Power$ 2 | Toughness$ 2 | SpellDescription$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Type Shear", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T5AnimateSpecKeysTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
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
};

// ---------------------------------------------------------------- reasons name the API

TEST(AnimateSpecKeys, AnimateReasonsNameTheApi)
{
    const QStringList reasons = animateReasons(QStringLiteral("AB$ Animate | ValidTgts$ Creature | Foo$ Purple"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Animate.Foo"))) << reasons.join(',').toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:Foo")));
    expectNamedParams(reasons, QStringLiteral("Animate"));

    // AnimateAll has its own name.
    const QStringList all = animateReasons(QStringLiteral("SP$ AnimateAll | ValidCards$ Land | Foo$ Purple"));
    EXPECT_TRUE(all.contains(QStringLiteral("param:AnimateAll.Foo"))) << all.join(',').toStdString();
    expectNamedParams(all, QStringLiteral("AnimateAll"));
}

TEST(AnimateSpecKeys, ContinuousGrantReasonsNameTheApi)
{
    // KeywordGrant: a key of another Continuous reader is attributed, not dropped.
    const KeywordGrant grant =
        KeywordGrant::parse(ScriptAbility::parse(QStringLiteral(
                                "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying | CalcKeywordN$ X")),
                            {}, true);
    EXPECT_TRUE(grant.unsupported.contains(QStringLiteral("param:Continuous.CalcKeywordN")))
        << grant.unsupported.join(',').toStdString();
    expectNamedParams(grant.unsupported, QStringLiteral("Continuous"));

    // AbilityGrant.
    const AbilityGrant ability =
        AbilityGrant::parse(ScriptAbility::parse(QStringLiteral(
                                "Mode$ Continuous | Affected$ Card.Self | AddAbility$ A | SetName$ Purple")),
                            CardFace{});
    EXPECT_TRUE(ability.unsupported.contains(QStringLiteral("param:Continuous.SetName")))
        << ability.unsupported.join(',').toStdString();
    expectNamedParams(ability.unsupported, QStringLiteral("Continuous"));

    // KeywordRemoval.
    const KeywordRemoval removal = KeywordRemoval::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Creature | RemoveKeyword$ Flying | Goad$ True")));
    EXPECT_TRUE(removal.unsupported.contains(QStringLiteral("param:Continuous.Goad")))
        << removal.unsupported.join(',').toStdString();
    expectNamedParams(removal.unsupported, QStringLiteral("Continuous"));
}

// ---------------------------------------------------------------- the five keys

TEST(AnimateSpecKeys, CharacteristicDefiningBesideAKeywordGrantIsRead)
{
    const KeywordGrant grant = KeywordGrant::parse(
        ScriptAbility::parse(QStringLiteral(
            "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flash | CharacteristicDefining$ True")),
        {}, true);
    EXPECT_TRUE(grant.unsupported.isEmpty()) << grant.unsupported.join(',').toStdString();
    EXPECT_EQ(grant.keywords, QStringList{QStringLiteral("Flash")});

    // A CDA line with no Affected$ defines the permanent itself; the keyword parser reads it like PtStatic.
    const KeywordGrant self = KeywordGrant::parse(
        ScriptAbility::parse(QStringLiteral(
            "Mode$ Continuous | AddKeyword$ Flash | CharacteristicDefining$ True | IsPresent$ Desert.YouCtrl")),
        {}, true);
    EXPECT_FALSE(self.unsupported.contains(QStringLiteral("affected:missing")))
        << self.unsupported.join(',').toStdString();
    EXPECT_EQ(self.affected.source, QStringLiteral("Card.Self"));
}

TEST(AnimateSpecKeys, AddPowerBesideAKeywordRemovalIsRead)
{
    const KeywordRemoval removal = KeywordRemoval::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 10 | "
                       "AddToughness$ 10 | RemoveKeyword$ Flying")));
    EXPECT_TRUE(removal.unsupported.isEmpty()) << removal.unsupported.join(',').toStdString();
    EXPECT_EQ(removal.keywords, QStringList{QStringLiteral("Flying")});
}

TEST(AnimateSpecKeys, HiddenKeywordsBecomeReadableKeywords)
{
    const AnimateSpec spec = AnimateSpec::parse(
        ScriptAbility::parse(QStringLiteral("AB$ Animate | ValidTgts$ Creature | Power$ 4 | Toughness$ 4 | "
                                            "HiddenKeywords$ CARDNAME can't attack or block. & "
                                            "CARDNAME must be blocked if able.")),
        {});
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_TRUE(spec.keywords.contains(QStringLiteral("can't attack"))) << spec.keywords.join(',').toStdString();
    EXPECT_TRUE(spec.keywords.contains(QStringLiteral("can't block"))) << spec.keywords.join(',').toStdString();
    EXPECT_TRUE(spec.keywords.contains(QStringLiteral("must be blocked if able")))
        << spec.keywords.join(',').toStdString();

    // Unreadable hidden text names the keyword instead of the parameter.
    const AnimateSpec odd = AnimateSpec::parse(
        ScriptAbility::parse(QStringLiteral("AB$ Animate | ValidTgts$ Creature | HiddenKeywords$ CARDNAME is purple.")),
        {});
    EXPECT_TRUE(odd.unsupported.contains(QStringLiteral("keyword:HIDDEN CARDNAME is purple.")))
        << odd.unsupported.join(',').toStdString();
}

TEST(AnimateSpecKeys, RemoveTypesAreKeptAndApplied)
{
    const AnimateSpec spec = AnimateSpec::parse(
        ScriptAbility::parse(QStringLiteral("AB$ Animate | ValidTgts$ Land.Snow | RemoveTypes$ Snow")), {});
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_EQ(spec.removeTypes, QStringList{QStringLiteral("Snow")});
    EXPECT_TRUE(spec.changesTypes());

    QStringList types{QStringLiteral("Land"), QStringLiteral("Snow"), QStringLiteral("Forest")};
    applyTypeChange(types, false, false, false, {}, false, spec.removeTypes);
    EXPECT_EQ(types, (QStringList{QStringLiteral("Land"), QStringLiteral("Forest")}));

    // Removing a card type drops the subtypes that need it (CR 205.1b).
    QStringList artifact{QStringLiteral("Artifact"), QStringLiteral("Equipment")};
    applyTypeChange(artifact, false, false, false, {}, false, {QStringLiteral("Artifact")});
    EXPECT_TRUE(artifact.isEmpty()) << artifact.join(',').toStdString();

    // A type added beside the removal is applied after it.
    QStringList both{QStringLiteral("Creature"), QStringLiteral("Bear")};
    applyTypeChange(both, false, false, false, {QStringLiteral("Bear")}, false, {QStringLiteral("Bear")});
    EXPECT_TRUE(both.contains(QStringLiteral("Bear")));
}

TEST(AnimateSpecKeys, RemoveKeywordsKeepEveryReadableKeyword)
{
    const AnimateSpec spec = AnimateSpec::parse(
        ScriptAbility::parse(QStringLiteral("AB$ AnimateAll | ValidCards$ Permanent.OppCtrl | RemoveKeywords$ Hexproof "
                                            "& Indestructible & Protection & Shroud & Ward")),
        {});
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_EQ(spec.removeKeywords.size(), 5) << spec.removeKeywords.join(',').toStdString();

    // A bare family name takes every parameterised form; anything else is an exact match.
    EXPECT_TRUE(keywordRemovalMatches(QStringLiteral("Protection"), QStringLiteral("Protection from black")));
    EXPECT_TRUE(keywordRemovalMatches(QStringLiteral("Ward"), QStringLiteral("Ward:2")));
    EXPECT_TRUE(keywordRemovalMatches(QStringLiteral("Flying"), QStringLiteral("Flying")));
    EXPECT_FALSE(keywordRemovalMatches(QStringLiteral("Protection"), QStringLiteral("Hexproof")));
    EXPECT_FALSE(keywordRemovalMatches(QStringLiteral("Ward"), QStringLiteral("Protection from black")));

    // The Aura's enchant restriction lives apart from the keyword walk: a readable one is kept as an enchant removal.
    const AnimateSpec enchant = AnimateSpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ Animate | Defined$ Self | RemoveKeywords$ Enchant:Creature")), {});
    EXPECT_TRUE(enchant.unsupported.isEmpty()) << enchant.unsupported.join(',').toStdString();
    EXPECT_EQ(enchant.removeEnchantKeywords, QStringList{QStringLiteral("Enchant:Creature")});
    EXPECT_TRUE(enchant.removeKeywords.isEmpty());
}

// ---------------------------------------------------------------- server: RemoveTypes

TEST_F(T5AnimateSpecKeysTest, RemoveTypesAnimationRemovesAndUndoRestores)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Type Shear", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, true).types.contains(QStringLiteral("Bear")));
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    const rules::CardFacts facts = serverrules::factsOf(server.library, bear, true);
    EXPECT_FALSE(facts.types.contains(QStringLiteral("Bear"))) << facts.types.join(',').toStdString();
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Creature")));
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    GameEventStorage after;
    game->recomputeStatics(after);
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, true).types.contains(QStringLiteral("Bear")));
}

} // namespace
