/** @file shuffle_defined_player_test.cpp
 *  @brief #4504: Shuffle reads Defined$ through definedresolver::resolvePlayers, its refusals have their own texts,
 *         and every player form the resolver supports is handled or refused with a reason naming the form. Includes
 *         the real Knowledge Exploitation script when FORGE_CARDSFOLDER is set.
 *  @ingroup Tests
 */

#include "game/defined_resolver.h"
#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/repeat_each.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"insight", "Name:Test Insight\nManaCost:1 U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"remember_shuffle",
     "Name:Test Remember Shuffle\nManaCost:1 U\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Library | Destination$ Library | ChangeType$ Card | "
     "ChangeNum$ 1 | RememberChanged$ True | Reveal$ True | Shuffle$ False | DefinedPlayer$ Targeted | Chooser$ You | "
     "SubAbility$ DBShuffle\n"
     "SVar:DBShuffle:DB$ Shuffle | Defined$ RememberedController\n"},
    {"active_shuffle", "Name:Test Active Shuffle\nManaCost:1 U\nTypes:Sorcery\n"
                       "A:SP$ Shuffle | Defined$ ActivePlayer\n"},
};

QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

QString realScript(const char *relativePath)
{
    const QString folder = cardsFolder();
    if (folder.isEmpty()) {
        return {};
    }
    QFile file(folder + QStringLiteral("/") + QString::fromLatin1(relativePath));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

std::string makeDeck(bool knowledgeExploitation)
{
    DeckList deck;
    if (knowledgeExploitation) {
        deck.addCard("Knowledge Exploitation", "main");
        deck.addCard("Test Insight", "main");
        deck.addCard("Test Insight", "main");
    } else {
        for (int i = 0; i < 3; ++i) {
            deck.addCard("Test Remember Shuffle", "main");
        }
        for (int i = 0; i < 2; ++i) {
            deck.addCard("Test Active Shuffle", "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ShuffleDefinedPlayerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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
        const QString knowledge = realScript("k/knowledge_exploitation.txt");
        if (!knowledge.isEmpty()) {
            server.library.addScript("knowledge_exploitation", knowledge);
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

    void startGame(int playerCount = 3, bool knowledgeExploitation = false)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = playerCount,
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
        for (int i = 0; i < playerCount; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < playerCount; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck(knowledgeExploitation));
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

    /// Moves the first @p name from hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to),
                                           int(zone(player, to)->getCards().size()), 0),
                          Response::RespOk);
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

    /// Leaves at least one card called @p name in @p player's library.
    static void ensureInLibrary(Server_Player *player, const QString &name)
    {
        for (const Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            if (card->getName() == name) {
                return;
            }
        }
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        for (Server_Card *card : hand->getCards()) {
            if (card->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(card->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, hand, {&move}, zone(player, ZoneNames::DECK), 0, 0), Response::RespOk);
            return;
        }
        ADD_FAILURE() << "no " << name.toStdString();
    }

    /// Moves every card with a name in @p names out of @p player's library into @p to.
    static void clearLibrary(Server_Player *player, const QStringList &names, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (;;) {
            int index = -1;
            const QList<Server_Card *> cards = deck->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (names.contains(cards[i]->getName())) {
                    index = i;
                    break;
                }
            }
            if (index < 0) {
                return;
            }
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, zone(player, to), 0, 0), Response::RespOk);
        }
    }

    static void aim(Server_Player *caster,
                    Server_Card *spell,
                    Server_Player *targetPlayer,
                    Server_Card *targetCard = nullptr,
                    const char *targetZone = nullptr)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(targetPlayer->getPlayerId());
        if (targetCard) {
            arrow.set_target_zone(targetZone);
            arrow.set_target_card_id(targetCard->getId());
        } else {
            arrow.set_target_card_id(-1);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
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

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }

    static void collectShuffles(const GameEventStorage &ges, QList<int> &whoShuffled)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_Shuffle::ext)) {
                whoShuffled.append(event.player_id());
            }
        }
    }

    /// Resolves Knowledge Exploitation, answering yes to the optional free cast and picking Test Insight when
    /// @p pickCard is true (or taking no card otherwise). Collects the shuffles and refusals of every step.
    void runKnowledgeExploitation(Server_Card *spell,
                                  bool pickCard,
                                  QList<int> &shuffled,
                                  QStringList &refusals,
                                  bool &sawPickPrompt)
    {
        sawPickPrompt = false;
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        collectShuffles(ges, shuffled);
        if (!refusalOf(ges).isEmpty()) {
            refusals.append(refusalOf(ges));
        }
        Event_PromptRequest request = requestOf(ges);
        while (request.has_prompt()) {
            EXPECT_EQ(request.prompt().responder_player_id(), players[0]->getPlayerId());
            GameEventStorage step;
            if (request.prompt().kind() == ServerInfo_Prompt::PICK_CARDS) {
                sawPickPrompt = true;
                if (!pickCard) {
                    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {}, step), Response::RespOk);
                } else {
                    int pickIndex = -1;
                    for (int i = 0; i < request.prompt().options_size(); ++i) {
                        if (request.prompt().options(i).card().name() == "Test Insight") {
                            pickIndex = i;
                            break;
                        }
                    }
                    ASSERT_GE(pickIndex, 0) << request.prompt().text();
                    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {unsigned(pickIndex)}, step),
                              Response::RespOk);
                }
            } else {
                ASSERT_EQ(request.prompt().kind(), ServerInfo_Prompt::CONFIRM) << request.prompt().text();
                ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {0}, step), Response::RespOk);
            }
            collectShuffles(step, shuffled);
            if (!refusalOf(step).isEmpty()) {
                refusals.append(refusalOf(step));
            }
            request = requestOf(step);
        }
    }
};

/// All player forms the shared parser/resolver knows. The guard below checks each one resolvePlayers accepts in the
/// fixture context: Shuffle handles the single-player forms and refuses the rest with a reason naming the form.
QStringList allPlayerForms()
{
    return {
        QStringLiteral("You"),
        QStringLiteral("Player"),
        QStringLiteral("Opponent"),
        QStringLiteral("Player.Opponent"),
        QStringLiteral("Player.Other"),
        QStringLiteral("ChosenPlayer"),
        QStringLiteral("Player.Chosen"),
        QStringLiteral(".Chosen"),
        QStringLiteral("ChosenCardController"),
        QStringLiteral("Promised"),
        QStringLiteral("Remembered"),
        QStringLiteral("TargetedController"),
        QStringLiteral("TargetedOwner"),
        QStringLiteral("Targeted"),
        QStringLiteral("TargetedPlayer"),
        QStringLiteral("ThisTargetedPlayer"),
        QStringLiteral("Player.targetedBy"),
        QStringLiteral("TargetedAndYou"),
        QStringLiteral(".Chosen,You"),
        QStringLiteral("NonTargeted"),
        QStringLiteral("Player.NonTargeted"),
        QStringLiteral("NonTargetedController"),
        QStringLiteral("Player.NonTargetedController"),
        QStringLiteral("TargetedOrController"),
        QStringLiteral("ParentTargetedController"),
        QStringLiteral("ParentTarget"),
        QStringLiteral("ImprintedController"),
        QStringLiteral("ImprintedOwner"),
        QStringLiteral("RememberedOwner"),
        QStringLiteral("RememberedController"),
        QStringLiteral("DelayTriggerRememberedController"),
        QStringLiteral("NonRememberedOwner"),
        QStringLiteral("NonRememberedController"),
        QStringLiteral("OppNonRememberedController"),
        QStringLiteral("Player.IsRemembered"),
        QStringLiteral("Opponent.IsRemembered"),
        QStringLiteral("Opponent.!IsRemembered"),
        QStringLiteral("TriggeredPlayer"),
        QStringLiteral("TriggeredActivator"),
        QStringLiteral("TriggeredCardController"),
        QStringLiteral("TriggeredCardLKIController"),
        QStringLiteral("TriggeredCardOwner"),
        QStringLiteral("TriggeredCardOpponent"),
        QStringLiteral("NonTriggeredCardController"),
        QStringLiteral("NonTriggeredCardOwner"),
        QStringLiteral("TriggeredAttackerOwner"),
        QStringLiteral("TriggeredTargetController"),
        QStringLiteral("TriggeredDefendingPlayer"),
        QStringLiteral("TriggeredAttackedTarget"),
        QStringLiteral("TriggeredDefender"),
        QStringLiteral("DefendingPlayer"),
        QStringLiteral("TriggeredAttackerController"),
        QStringLiteral("TriggeredAttackingPlayer"),
        QStringLiteral("AttackingPlayer"),
        QStringLiteral("TriggeredBlockerController"),
        QStringLiteral("TriggeredTarget"),
        QStringLiteral("TriggeredTargets"),
        QStringLiteral("TriggeredOpponentVotedSame"),
        QStringLiteral("TriggeredOpponentVotedDiff"),
        QStringLiteral("TriggeredSourceController"),
        QStringLiteral("TriggeredSourcesController"),
        QStringLiteral("TriggeredSourceSAController"),
        QStringLiteral("TriggeredSpellAbilityController"),
        QStringLiteral("TriggeredCauseController"),
        QStringLiteral("OppNonTriggeredTarget"),
        QStringLiteral("EnchantedPlayer"),
        QStringLiteral("Player.EnchantedBy"),
        QStringLiteral("Player.!EnchantedBy"),
        QStringLiteral("EnchantedController"),
        QStringLiteral("Player.EnchantedController"),
        QStringLiteral("EnchantedOwner"),
        QStringLiteral("OriginalHostController"),
        QStringLiteral("EquippedController"),
        QStringLiteral("EquippedOwner"),
        QStringLiteral("SourceController"),
        QStringLiteral("Player.SourceController"),
        QStringLiteral("CardOwner"),
        QStringLiteral("Player.CardOwner"),
        QStringLiteral("Player.!CardOwner"),
        QStringLiteral("Player.ActivePlayer"),
        QStringLiteral("Player.Active"),
        QStringLiteral("NextPlayerToYourRight"),
        QStringLiteral("NextOpponentToYourLeft"),
        QStringLiteral("ChoosingPlayer"),
        QStringLiteral("Player.NotedForDiscard"),
        QStringLiteral("LostLifeThisTurn"),
        QStringLiteral("Player.LostLifeThisTurn"),
        QStringLiteral("Player.CardsInHandAtBeginningOfTurn"),
        QStringLiteral("Player.!CardsInHandAtBeginningOfTurn"),
        QStringLiteral("Player.TappedLandForManaThisTurn"),
        QStringLiteral("Player.attackedBySourceThisTurn"),
        QStringLiteral("Player.lifeEQ40"),
        QStringLiteral("Player.lifeEQ39"),
        QStringLiteral("Player.lifeEQX"),
        QStringLiteral("Player.withMostLife"),
        QStringLiteral("Player.withLowestLife"),
        QStringLiteral("Player.IsCorrupted"),
        QStringLiteral("Opponent.IsCorrupted"),
        QStringLiteral("Player.MaxSpeed"),
        QStringLiteral("Player.!MaxSpeed"),
        QStringLiteral("Player.isMonarch"),
        QStringLiteral("Player.controlsCreature.MultiColor"),
        QStringLiteral("Player.controlsPermanent.Artifact"),
        QStringLiteral("Player.HasCardsInHand_Card_EQ0"),
        QStringLiteral("Player.withMostTypeCreature"),
        QStringLiteral("Player.withMostCardsInHand"),
        QStringLiteral("Player.withFewerCardsInHandThanMost"),
        QStringLiteral("Player.withMoreLandsThanYou"),
        QStringLiteral("Opponent.hasMoreLife"),
        QStringLiteral("Player.Opponent+controlsCreature.MultiColor"),
        QStringLiteral("You & TriggeredDefender"),
        QStringLiteral("Player.OpponentOf TriggeredPlayer"),
        QStringLiteral("Spawner>TriggeredCardController"),
    };
}

} // namespace

TEST_F(ShuffleDefinedPlayerTest, RememberedControllerShufflesTheRememberedCardsController)
{
    startGame();
    ensureInLibrary(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Remember Shuffle", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_TRUE(pick.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {0}, done), Response::RespOk)
        << refusalOf(done).toStdString() << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(done).isEmpty()) << refusalOf(done).toStdString();
    QList<int> shuffled;
    collectShuffles(ges, shuffled);
    collectShuffles(done, shuffled);
    EXPECT_TRUE(shuffled.contains(players[1]->getPlayerId())) << "the remembered card's controller shuffles";
    EXPECT_FALSE(shuffled.contains(players[0]->getPlayerId())) << "not the caster";
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
}

TEST_F(ShuffleDefinedPlayerTest, ActivePlayerShufflesTheActivePlayersLibrary)
{
    startGame();
    game->setActivePlayer(players[1]->getPlayerId());
    Server_Card *spell = put(players[0], "Test Active Shuffle", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
    QList<int> shuffled;
    collectShuffles(ges, shuffled);
    EXPECT_EQ(shuffled, (QList<int>{players[1]->getPlayerId()}));
}

TEST_F(ShuffleDefinedPlayerTest, RefusalsHaveTheirOwnTextAndNameTheForm)
{
    startGame();
    const EffectHandler *handler = EffectHandlerRegistry::instance().find(QStringLiteral("Shuffle"));
    ASSERT_NE(handler, nullptr);
    auto planShuffle = [&](const QString &form, const EffectPlanContext &ctx) {
        const rules::ScriptAbility link =
            rules::ScriptAbility::parse(QStringLiteral("DB$ Shuffle | Defined$ %1").arg(form));
        EffectPlan plan;
        return handler->plan(link, ctx, plan);
    };
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.library = &server.library;
    ctx.players = {players[0], players[1], players[2]};

    // No caster: its own refusal, not the unknown-form one.
    const QString noCaster = planShuffle(QStringLiteral("You"), ctx);
    ASSERT_FALSE(noCaster.isEmpty());

    ctx.caster = players[0];

    // A targeted link without its target player.
    EffectPlanContext targetedCtx = ctx;
    targetedCtx.targeted = true;
    const QString noTarget = planShuffle(QStringLiteral("You"), targetedCtx);
    ASSERT_FALSE(noTarget.isEmpty());

    // A form the shared resolver does not know: its refusal names the form.
    const QString unknownForm = QStringLiteral("Player.Bogus");
    const QString unknown = planShuffle(unknownForm, ctx);
    ASSERT_FALSE(unknown.isEmpty());
    EXPECT_TRUE(unknown.contains(unknownForm)) << unknown.toStdString();

    // Several players named.
    const QString several = planShuffle(QStringLiteral("Opponent"), ctx);
    ASSERT_FALSE(several.isEmpty());
    EXPECT_TRUE(several.contains(QStringLiteral("names no single player"))) << several.toStdString();
    EXPECT_TRUE(several.contains(QStringLiteral("Opponent"))) << several.toStdString();

    // Nobody named.
    const QString nobody = planShuffle(QStringLiteral("ChosenPlayer"), ctx);
    ASSERT_FALSE(nobody.isEmpty());
    EXPECT_TRUE(nobody.contains(QStringLiteral("ChosenPlayer"))) << nobody.toStdString();

    const QSet<QString> reasons = {noCaster, noTarget, unknown, several, nobody};
    EXPECT_EQ(reasons.size(), 5) << "each refusal has its own text";
}

TEST_F(ShuffleDefinedPlayerTest, EveryPlayerFormResolverSupportsIsHandledOrRefusedByName)
{
    startGame();
    Server_Card *rememberedCard = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *casterCard = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *attacker = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *host = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *source = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *offer = put(players[0], "Test Bear", ZoneNames::STACK);
    ASSERT_NE(rememberedCard, nullptr);
    ASSERT_NE(casterCard, nullptr);
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(source, nullptr);
    ASSERT_NE(offer, nullptr);
    source->setEnchantedPlayerId(players[1]->getPlayerId());
    source->setParentCard(host);
    offer->setOriginalHost(source);

    TriggerEventRecord record;
    record.player = players[0]->getPlayerId();
    record.activator = players[1]->getPlayerId();
    record.cardController = players[2]->getPlayerId();
    record.owner = players[1]->getPlayerId();
    record.defendingPlayer = players[2]->getPlayerId();
    record.attackerController = players[0]->getPlayerId();
    record.damagedPlayer = players[1]->getPlayerId();
    record.causeController = players[1]->getPlayerId();
    record.blockerController = players[1]->getPlayerId();
    record.damageSourceController = players[1]->getPlayerId();
    record.card = rememberedCard;
    record.cardZoneChanges = rememberedCard->getZoneChanges();
    record.attacker = attacker;
    record.attackerZoneChanges = attacker->getZoneChanges();
    record.blocker = attacker;
    record.blockerZoneChanges = attacker->getZoneChanges();
    record.damageSource = attacker;
    record.damageSourceZoneChanges = attacker->getZoneChanges();
    record.batch.append(rememberedCard);
    record.batchZoneChanges.append(rememberedCard->getZoneChanges());
    record.eventTargetPlayers = {players[1]->getPlayerId()};
    record.votedSame = {players[1]->getPlayerId()};
    record.votedDiff = {players[2]->getPlayerId()};
    offer->setOfferedEvent(record);

    RememberedCards remembered;
    remembered.produced = true;
    remembered.cards = {rememberedCard};
    remembered.playersProduced = true;
    remembered.players = {players[1]};
    remembered.chosenProduced = true;
    remembered.chosen = {rememberedCard};
    remembered.imprintedProduced = true;
    remembered.imprinted = {rememberedCard};

    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.spell = offer;
    ctx.sourcePermanent = source;
    ctx.players = {players[0], players[1], players[2]};
    ctx.remembered = &remembered;
    ctx.chosenPlayer = players[1];
    ctx.targetPlayer = players[1];
    ctx.targetedController = players[1];
    ctx.targetedOwner = players[1];
    ctx.parentTargets = {{players[1], nullptr, players[1]}};
    ctx.parentTargetController = players[1];
    game->setActivePlayer(players[1]->getPlayerId());

    const EffectHandler *handler = EffectHandlerRegistry::instance().find(QStringLiteral("Shuffle"));
    ASSERT_NE(handler, nullptr);

    int handled = 0;
    int refused = 0;
    int resolverRefused = 0;
    for (const QString &form : allPlayerForms()) {
        QList<Server_Player *> named;
        const QString resolverReason = definedresolver::resolvePlayers(rules::PlayerSpec::parse(form), ctx, named);
        const rules::ScriptAbility link =
            rules::ScriptAbility::parse(QStringLiteral("DB$ Shuffle | Defined$ %1").arg(form));
        EffectPlan plan;
        const QString reason = handler->plan(link, ctx, plan);
        if (!resolverReason.isEmpty()) {
            // The form is not supported in this context: Shuffle gives the shared resolver's refusal.
            EXPECT_EQ(reason, resolverReason) << form.toStdString();
            ++resolverRefused;
            continue;
        }
        if (reason.isEmpty()) {
            EXPECT_EQ(named.size(), 1) << form.toStdString();
            EXPECT_EQ(plan.effects.size(), 1) << form.toStdString();
            ++handled;
        } else {
            EXPECT_TRUE(reason.contains(form)) << form.toStdString() << " -> " << reason.toStdString();
            if (named.size() > 1) {
                EXPECT_TRUE(reason.contains(QStringLiteral("names no single player"))) << form.toStdString();
            } else if (named.isEmpty()) {
                EXPECT_TRUE(reason.contains(QStringLiteral("names nobody"))) << form.toStdString();
            }
            ++refused;
        }
    }
    EXPECT_GT(handled, 0);
    EXPECT_GT(refused, 0);
    EXPECT_GT(resolverRefused, 0);
}

TEST_F(ShuffleDefinedPlayerTest, KnowledgeExploitationResolvesThroughTheShuffle)
{
    if (realScript("k/knowledge_exploitation.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(3, true);
    ensureInLibrary(players[1], "Test Insight");
    Server_Card *spell = put(players[0], "Knowledge Exploitation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);

    QList<int> shuffled;
    QStringList refusals;
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    collectShuffles(ges, shuffled);
    if (!refusalOf(ges).isEmpty()) {
        refusals.append(refusalOf(ges));
    }
    Event_PromptRequest request = requestOf(ges);
    // The search picks Test Insight (when asked), then the optional free cast is declined so the remembered
    // card stays in the library and the shuffle completes.
    while (request.has_prompt()) {
        EXPECT_EQ(request.prompt().responder_player_id(), players[0]->getPlayerId());
        unsigned reply = 1; // not an initializer_list: assigning one would leave it naming a dead array
        if (request.prompt().kind() == ServerInfo_Prompt::PICK_CARDS) {
            int pickIndex = -1;
            for (int i = 0; i < request.prompt().options_size(); ++i) {
                if (request.prompt().options(i).card().name() == "Test Insight") {
                    pickIndex = i;
                    break;
                }
            }
            ASSERT_GE(pickIndex, 0) << request.prompt().text();
            reply = unsigned(pickIndex);
        } else {
            ASSERT_EQ(request.prompt().kind(), ServerInfo_Prompt::CONFIRM) << request.prompt().text();
        }
        GameEventStorage step;
        ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {reply}, step), Response::RespOk);
        collectShuffles(step, shuffled);
        if (!refusalOf(step).isEmpty()) {
            refusals.append(refusalOf(step));
        }
        request = requestOf(step);
    }

    EXPECT_TRUE(refusals.isEmpty()) << refusals.join(QStringLiteral("; ")).toStdString();
    EXPECT_TRUE(shuffled.contains(players[1]->getPlayerId())) << "target opponent shuffles their library";
    EXPECT_FALSE(shuffled.contains(players[0]->getPlayerId())) << "not the caster";
}

TEST_F(ShuffleDefinedPlayerTest, KnowledgeExploitationCastsTheRememberedCardFromTheOpponentsLibrary)
{
    if (realScript("k/knowledge_exploitation.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(3, true);
    ensureInLibrary(players[1], "Test Insight");
    const int insightsInLibraryBefore = std::count_if(
        zone(players[1], ZoneNames::DECK)->getCards().cbegin(), zone(players[1], ZoneNames::DECK)->getCards().cend(),
        [](const Server_Card *card) { return card->getName() == "Test Insight"; });
    ASSERT_GT(insightsInLibraryBefore, 0);
    Server_Card *spell = put(players[0], "Knowledge Exploitation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);

    QList<int> shuffled;
    QStringList refusals;
    bool sawPickPrompt = false;
    runKnowledgeExploitation(spell, true, shuffled, refusals, sawPickPrompt);
    EXPECT_TRUE(sawPickPrompt);

    EXPECT_TRUE(refusals.isEmpty()) << refusals.join(QStringLiteral("; ")).toStdString();
    EXPECT_TRUE(shuffled.contains(players[1]->getPlayerId())) << "target opponent shuffles their library";
    EXPECT_FALSE(shuffled.contains(players[0]->getPlayerId())) << "not the caster";
    bool castOnStack = false;
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card != spell && card->getName() == "Test Insight") {
            castOnStack = true;
        }
    }
    EXPECT_TRUE(castOnStack) << "the accepted free cast puts Test Insight on the caster's stack";
    const int insightsInLibraryAfter = std::count_if(
        zone(players[1], ZoneNames::DECK)->getCards().cbegin(), zone(players[1], ZoneNames::DECK)->getCards().cend(),
        [](const Server_Card *card) { return card->getName() == "Test Insight"; });
    EXPECT_EQ(insightsInLibraryAfter, insightsInLibraryBefore - 1) << "the card was cast from the opponent's library";
}

TEST_F(ShuffleDefinedPlayerTest, KnowledgeExploitationWithNoInstantOrSorceryStillShufflesTheOpponent)
{
    if (realScript("k/knowledge_exploitation.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(3, true);
    clearLibrary(players[1], {"Test Insight", "Knowledge Exploitation"}, ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Knowledge Exploitation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);

    QList<int> shuffled;
    QStringList refusals;
    bool sawPickPrompt = false;
    runKnowledgeExploitation(spell, false, shuffled, refusals, sawPickPrompt);
    EXPECT_FALSE(sawPickPrompt) << "no instant or sorcery in the library, so nothing is offered";
    EXPECT_TRUE(refusals.isEmpty()) << refusals.join(QStringLiteral("; ")).toStdString();
    EXPECT_TRUE(shuffled.contains(players[1]->getPlayerId())) << "target opponent shuffles their library";
    EXPECT_FALSE(shuffled.contains(players[0]->getPlayerId())) << "not the caster";
}

TEST_F(ShuffleDefinedPlayerTest, KnowledgeExploitationChoosingNoCardStillShufflesTheOpponent)
{
    if (realScript("k/knowledge_exploitation.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(3, true);
    ensureInLibrary(players[1], "Test Insight");
    const int insightsInLibraryBefore = std::count_if(
        zone(players[1], ZoneNames::DECK)->getCards().cbegin(), zone(players[1], ZoneNames::DECK)->getCards().cend(),
        [](const Server_Card *card) { return card->getName() == "Test Insight"; });
    Server_Card *spell = put(players[0], "Knowledge Exploitation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);

    QList<int> shuffled;
    QStringList refusals;
    bool sawPickPrompt = false;
    runKnowledgeExploitation(spell, false, shuffled, refusals, sawPickPrompt);
    EXPECT_TRUE(sawPickPrompt);
    EXPECT_TRUE(refusals.isEmpty()) << refusals.join(QStringLiteral("; ")).toStdString();
    EXPECT_TRUE(shuffled.contains(players[1]->getPlayerId())) << "target opponent shuffles their library";
    EXPECT_FALSE(shuffled.contains(players[0]->getPlayerId())) << "not the caster";
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(card != spell && card->getName() == "Test Insight") << "nothing was cast";
    }
    const int insightsInLibraryAfter = std::count_if(
        zone(players[1], ZoneNames::DECK)->getCards().cbegin(), zone(players[1], ZoneNames::DECK)->getCards().cend(),
        [](const Server_Card *card) { return card->getName() == "Test Insight"; });
    EXPECT_EQ(insightsInLibraryAfter, insightsInLibraryBefore);
}
