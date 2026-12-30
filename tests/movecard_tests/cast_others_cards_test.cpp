/** @file cast_others_cards_test.cpp
 *  @brief CAST-OTHERS: a player casts a card another player owns through a play permission, with Command_MoveCard.
 *         Made-up cards; the exile-and-permit lines are those of real Forge scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_stack_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

class RecordingUserInterface : public Server_AbstractUserInterface
{
public:
    RecordingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
            seen += event.SerializeAsString();
            if (event.HasExtension(Event_StackChanged::ext)) {
                lastStack.CopyFrom(event.GetExtension(Event_StackChanged::ext));
            }
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                reasons += QString::fromStdString(notice.reason()) + QLatin1Char('\n');
                notices.append(notice.notice_type());
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    std::string seen; ///< every event this client was sent, serialized
    Event_StackChanged lastStack;
    QString reasons;
    QList<int> notices;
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
    // Stolen Strategy's own three links, on a sorcery instead of an upkeep trigger.
    {"strategy", "Name:Test Strategy\nManaCost:R\nTypes:Sorcery\n"
                 "A:SP$ Dig | Defined$ Player.Opponent | DigNum$ 1 | DestinationZone$ Exile | RememberChanged$ True | "
                 "SubAbility$ DBEffect\n"
                 "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | ForgetOnMoved$ Exile | "
                 "RememberObjects$ Remembered | SubAbility$ DBCleanup\n"
                 "SVar:STPlay:Mode$ Continuous | MayPlay$ True | MayPlayIgnoreColor$ True | "
                 "Affected$ Card.IsRemembered+nonLand | AffectedZone$ Exile | Description$ x\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Hostage Taker's links without the host-bound duration, on a sorcery.
    {"hostage",
     "Name:Test Hostage\nManaCost:U\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.Other,Artifact.Other | "
     "TgtPrompt$ Select another target creature or artifact | RememberChanged$ True | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | "
     "Duration$ Permanent | ForgetOnMoved$ Exile | SubAbility$ DBCleanup\n"
     "SVar:STPlay:Mode$ Continuous | MayPlay$ True | MayPlayIgnoreType$ True | "
     "Affected$ Card.IsRemembered+nonLand | AffectedZone$ Exile | Description$ x\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:G\nTypes:Creature Bear\nPT:2/2\n"},
    {"study", "Name:Test Study\nManaCost:U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"deny", "Name:Test Deny\nManaCost:U\nTypes:Instant\nA:SP$ Counter | TargetType$ Spell | ValidTgts$ Card\n"},
    {"slay", "Name:Test Slay\nManaCost:B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"gainer",
     "Name:Test Gainer\nManaCost:1 W\nTypes:Enchantment\n"
     "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"trinket", "Name:Test Trinket\nManaCost:0\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"vault", "Name:Test Vault\nManaCost:2\nTypes:Artifact\n"
              "S:Mode$ Continuous | Affected$ Card.nonLand | AffectedZone$ Exile | EffectZone$ Battlefield | "
              "MayPlay$ True | MayPlayLimit$ 1 | Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Strategy", "Test Hostage", "Test Bear", "Test Bear", "Test Study", "Test Study",
                             "Test Deny", "Test Slay", "Test Gainer", "Test Vault", "Test Trinket"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kPlayers = 3;
constexpr int kMainPhase = 3;

class CastOthersCardsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[kPlayers];
    RecordingUserInterface *uis[kPlayers] = {};
    Server_Game *game = nullptr;
    Server_Player *players[kPlayers] = {};
    Server_Player *a = nullptr; ///< the active player, who gets the permissions
    Server_Player *b = nullptr; ///< the owner of the cards
    Server_Player *c = nullptr;
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < kPlayers; ++i) {
            users[i].set_name(std::string("Player") + char('A' + i));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new RecordingUserInterface(&server, users[i]);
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
                          .maxPlayers = kPlayers,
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
        for (int i = 0; i < kPlayers; ++i) {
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
        const int active = players[0]->getPlayerId() == game->getActivePlayer()   ? 0
                           : players[1]->getPlayerId() == game->getActivePlayer() ? 1
                                                                                  : 2;
        a = players[active];
        b = players[(active + 1) % kPlayers];
        c = players[(active + 2) % kPlayers];
        GameCommand phase;
        phase.MutableExtension(Command_SetActivePhase::ext)->set_phase(kMainPhase);
        ASSERT_EQ(send(a, phase), Response::RespOk);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static Server_CardZone *zone(const Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Puts the first card called @p name from the library into @p to, outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to, bool faceDown = false)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            Server_Card *card = deck->getCards().at(i);
            if (card->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                move.set_face_down(faceDown);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone(player, to), 0, 0), Response::RespOk);
                return card;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    GameCommand moveCommand(const Server_Player *from,
                            const char *fromZone,
                            const QList<Server_Card *> &cards,
                            const Server_Player *to,
                            const char *toZone)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(from->getPlayerId());
        move->set_start_zone(fromZone);
        move->set_target_player_id(to->getPlayerId());
        move->set_target_zone(toZone);
        move->set_x(0);
        move->set_y(0);
        for (const Server_Card *card : cards) {
            move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        return command;
    }

    Response::ResponseCode move(Server_Player *mover,
                                const Server_Player *from,
                                const char *fromZone,
                                Server_Card *card,
                                const Server_Player *to,
                                const char *toZone)
    {
        return send(mover, moveCommand(from, fromZone, {card}, to, toZone));
    }

    /// The cast under test: @p caster moves @p owner's exiled card onto their own stack.
    Response::ResponseCode cast(Server_Player *caster, const Server_Player *owner, Server_Card *card)
    {
        return move(caster, owner, ZoneNames::EXILE, card, caster, ZoneNames::STACK);
    }

    serverrules::PlayPermission grant(const Server_Player *to, Server_Card *card, int group = 0)
    {
        serverrules::PlayPermission p;
        p.playerId = to->getPlayerId();
        p.cardPlayerId = card->getZone()->getPlayer()->getPlayerId();
        p.zone = card->getZone()->getName();
        p.cardId = card->getId();
        p.sourcePlayerId = to->getPlayerId();
        p.duration = serverrules::PlayDuration::ThisTurn;
        p.epoch = game->getTurnHistoryEpoch();
        p.limitGroup = group;
        p.card = card;
        game->getPlayBook().add(p);
        return p;
    }

    QList<int> permitted(const Server_Player *player)
    {
        QList<int> ids;
        for (const auto &p : serverrules::playPermissionsOf(game, server.library, player->getPlayerId())) {
            ids.append(p.cardId);
        }
        return ids;
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    Response::ResponseCode target(Server_Player *from,
                                  const Server_Card *source,
                                  const Server_Player *to,
                                  const char *targetZone,
                                  const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(targetZone);
        cmd->set_target_card_id(card->getId());
        return send(from, command);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *found : player->getCounters()) {
            if (found->getName() == name) {
                return found;
            }
        }
        return nullptr;
    }

    Response::ResponseCode pay(Server_Player *player, const Server_Card *spell)
    {
        GameCommand command;
        command.MutableExtension(Command_PayCost::ext)->set_card_id(spell->getId());
        return send(player, command);
    }

    /// The stack order is exactly the cards on the stacks, under the ids they have now, and clients were told so.
    void expectStackIs(const QList<const Server_Card *> &expected)
    {
        const QList<StackRef> &order = game->getStackOrder();
        ASSERT_EQ(order.size(), expected.size());
        ASSERT_EQ(uis[0]->lastStack.stack_order_size(), expected.size());
        for (int i = 0; i < expected.size(); ++i) {
            EXPECT_EQ(order[i].cardId, expected[i]->getId());
            EXPECT_EQ(order[i].playerId, expected[i]->getZone()->getPlayer()->getPlayerId());
            EXPECT_EQ(uis[0]->lastStack.stack_order(i).card_id(), expected[i]->getId());
        }
    }

    /// Every zone's cards, ids, faces and annotations, the stack order and the stored permissions.
    QStringList state()
    {
        QStringList out;
        for (const Server_Player *player : players) {
            for (const Server_CardZone *z : player->getZones()) {
                for (const Server_Card *card : z->getCards()) {
                    out << QStringLiteral("%1/%2/%3/%4/%5/%6")
                               .arg(player->getPlayerId())
                               .arg(z->getName())
                               .arg(quintptr(card))
                               .arg(card->getId())
                               .arg(card->getFaceDown())
                               .arg(card->getAnnotation());
                }
            }
            for (const Server_Counter *found : player->getCounters()) {
                out << QStringLiteral("%1=%2").arg(found->getName()).arg(found->getCount());
            }
            for (int id : permitted(player)) {
                out << QStringLiteral("may %1 %2").arg(player->getPlayerId()).arg(id);
            }
        }
        for (const StackRef &ref : game->getStackOrder()) {
            out << QStringLiteral("stack %1 %2").arg(ref.playerId).arg(ref.cardId);
        }
        return out;
    }

    void expectRefused(Server_Player *mover, const GameCommand &command)
    {
        const QStringList before = state();
        EXPECT_EQ(send(mover, command), Response::RespContextError);
        EXPECT_EQ(state(), before) << "a refusal changes nothing";
    }
};

} // namespace

TEST_F(CastOthersCardsTest, StolenStrategyLinesLetTheCasterCastAnOpponentsInstant)
{
    startGame();
    for (Server_Player *owner : {b, c}) { // the instant on top of each opponent's library
        Server_Card *top = place(owner, "Test Study", ZoneNames::HAND);
        CardToMove toTop;
        toTop.set_card_id(top->getId());
        GameEventStorage ges;
        ASSERT_EQ(owner->moveCard(ges, zone(owner, ZoneNames::HAND), {&toTop}, zone(owner, ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }
    Server_Card *strategy = place(a, "Test Strategy", ZoneNames::STACK);
    ASSERT_EQ(resolve(a, strategy), Response::RespOk) << uis[0]->reasons.toStdString();
    ASSERT_EQ(zone(b, ZoneNames::EXILE)->getCards().size(), 1);
    Server_Card *study = zone(b, ZoneNames::EXILE)->getCards().first();
    ASSERT_EQ(permitted(a).size(), 2);

    ASSERT_EQ(cast(a, b, study), Response::RespOk);
    ASSERT_EQ(study->getZone(), zone(a, ZoneNames::STACK));
    EXPECT_EQ(zone(a, ZoneNames::STACK)->getCard(study->getId()), study);
    EXPECT_EQ(study->getCastFromZone(), QString(ZoneNames::EXILE));
    EXPECT_EQ(study->getAnnotation(), QStringLiteral("Owner: ") + QString::fromStdString(b->getUserInfo()->name()));
    expectStackIs({study});
    EXPECT_EQ(permitted(a).size(), 1) << "only the other opponent's card is left to cast";

    ASSERT_EQ(move(a, a, ZoneNames::STACK, study, b, ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(permitted(a).size(), 2) << "the effect's own permission is back";
    expectStackIs({});
    ASSERT_EQ(cast(a, b, study), Response::RespOk);
    EXPECT_EQ(permitted(a).size(), 1);

    const int hand = zone(a, ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolve(a, study), Response::RespOk) << uis[0]->reasons.toStdString();
    EXPECT_EQ(zone(a, ZoneNames::HAND)->getCards().size(), hand + 1) << "the caster controls the spell";
    EXPECT_EQ(study->getZone(), zone(b, ZoneNames::GRAVE));
    EXPECT_TRUE(study->getAnnotation().isEmpty()) << study->getAnnotation().toStdString();
    expectStackIs({});
}

TEST_F(CastOthersCardsTest, HostageTakerLinesLetTheCasterCastACreatureThatGoesToItsOwnersGraveyard)
{
    startGame();
    Server_Card *bear = place(b, "Test Bear", ZoneNames::TABLE);
    Server_Card *hostage = place(a, "Test Hostage", ZoneNames::STACK);
    ASSERT_EQ(target(a, hostage, b, ZoneNames::TABLE, bear), Response::RespOk);
    ASSERT_EQ(resolve(a, hostage), Response::RespOk) << uis[0]->reasons.toStdString();
    ASSERT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE));

    ASSERT_EQ(cast(a, b, bear), Response::RespOk);
    expectStackIs({bear});
    counter(a, "u")->setCount(1); // MayPlayIgnoreType$: blue mana pays the bear's green
    uis[0]->reasons.clear();
    ASSERT_EQ(pay(a, bear), Response::RespOk) << uis[0]->reasons.toStdString();
    EXPECT_EQ(counter(a, "u")->getCount(), 0) << uis[0]->reasons.toStdString();

    ASSERT_EQ(move(a, a, ZoneNames::STACK, bear, a, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zone(a, ZoneNames::TABLE));
    EXPECT_TRUE(bear->getAnnotation().contains("Owner: " + QString::fromStdString(b->getUserInfo()->name())));
    expectStackIs({});

    Server_Card *slay = place(c, "Test Slay", ZoneNames::STACK);
    ASSERT_EQ(target(c, slay, a, ZoneNames::TABLE, bear), Response::RespOk);
    ASSERT_EQ(resolve(c, slay), Response::RespOk) << uis[0]->reasons.toStdString();
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::GRAVE));
    EXPECT_TRUE(bear->getAnnotation().isEmpty())
        << "it is back with its owner: " << bear->getAnnotation().toStdString();
}

TEST_F(CastOthersCardsTest, ACounteredSpellGoesToItsOwnersGraveyard)
{
    startGame();
    Server_Card *study = place(b, "Test Study", ZoneNames::EXILE);
    grant(a, study);
    ASSERT_EQ(cast(a, b, study), Response::RespOk);
    Server_Card *deny = place(c, "Test Deny", ZoneNames::STACK);
    ASSERT_EQ(target(c, deny, a, ZoneNames::STACK, study), Response::RespOk);
    ASSERT_EQ(resolve(c, deny), Response::RespOk) << uis[0]->reasons.toStdString();
    EXPECT_EQ(study->getZone(), zone(b, ZoneNames::GRAVE));
    expectStackIs({});
}

TEST_F(CastOthersCardsTest, UndoingACounteredFaceDownSpellKeepsTheStackOrderInStep)
{
    startGame();
    Server_Card *bear = place(a, "Test Bear", ZoneNames::HAND);
    GameCommand faceDown = moveCommand(a, ZoneNames::HAND, {bear}, a, ZoneNames::STACK);
    faceDown.MutableExtension(Command_MoveCard::ext)->mutable_cards_to_move()->mutable_card(0)->set_face_down(true);
    ASSERT_EQ(send(a, faceDown), Response::RespOk);
    expectStackIs({bear});
    const int faceDownId = bear->getId();
    Server_Card *deny = place(c, "Test Deny", ZoneNames::STACK);
    ASSERT_EQ(target(c, deny, a, ZoneNames::STACK, bear), Response::RespOk);
    expectStackIs({bear, deny});
    ASSERT_EQ(resolve(c, deny), Response::RespOk) << uis[0]->reasons.toStdString();
    ASSERT_EQ(bear->getZone(), zone(a, ZoneNames::GRAVE));
    expectStackIs({});

    ASSERT_EQ(undoResolve(c), Response::RespOk) << uis[0]->reasons.toStdString();
    ASSERT_EQ(bear->getZone(), zone(a, ZoneNames::STACK));
    EXPECT_TRUE(bear->getFaceDown());
    EXPECT_EQ(bear->getId(), faceDownId);
    EXPECT_EQ(zone(a, ZoneNames::STACK)->getCard(faceDownId), bear);
    expectStackIs({bear, deny});
}

TEST_F(CastOthersCardsTest, UndoingACounteredSpellCastFromAnotherPlayersZoneKeepsItsStackId)
{
    startGame();
    (void)b->newCardId(); // make the owner's next id differ from the caster's
    Server_Card *study = place(b, "Test Study", ZoneNames::EXILE);
    grant(a, study);
    ASSERT_EQ(cast(a, b, study), Response::RespOk);
    const int stackId = study->getId();
    expectStackIs({study});
    Server_Card *deny = place(c, "Test Deny", ZoneNames::STACK);
    ASSERT_EQ(target(c, deny, a, ZoneNames::STACK, study), Response::RespOk);
    expectStackIs({study, deny});
    ASSERT_EQ(resolve(c, deny), Response::RespOk) << uis[0]->reasons.toStdString();
    ASSERT_EQ(study->getZone(), zone(b, ZoneNames::GRAVE));
    EXPECT_NE(study->getId(), stackId);
    expectStackIs({});

    ASSERT_EQ(undoResolve(c), Response::RespOk) << uis[0]->reasons.toStdString();
    ASSERT_EQ(study->getZone(), zone(a, ZoneNames::STACK));
    EXPECT_EQ(study->getId(), stackId);
    EXPECT_EQ(zone(a, ZoneNames::STACK)->getCard(stackId), study);
    expectStackIs({study, deny});
}

TEST_F(CastOthersCardsTest, APermissionForAnOpponentsGraveyardCardWorksToo)
{
    startGame();
    Server_Card *study = place(b, "Test Study", ZoneNames::GRAVE);
    grant(a, study);
    ASSERT_EQ(move(a, b, ZoneNames::GRAVE, study, a, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(study->getCastFromZone(), QString(ZoneNames::GRAVE));
    expectStackIs({study});
}

TEST_F(CastOthersCardsTest, OnesOwnFaceDownCardLeavesNoPhantomOnTheStack)
{
    startGame();
    Server_Card *bear = place(a, "Test Bear", ZoneNames::HAND);
    GameCommand faceDown = moveCommand(a, ZoneNames::HAND, {bear}, a, ZoneNames::STACK);
    faceDown.MutableExtension(Command_MoveCard::ext)->mutable_cards_to_move()->mutable_card(0)->set_face_down(true);
    ASSERT_EQ(send(a, faceDown), Response::RespOk);
    expectStackIs({bear}); // the card gets a new id on the way
    ASSERT_EQ(move(a, a, ZoneNames::STACK, bear, a, ZoneNames::HAND), Response::RespOk);
    expectStackIs({});
}

TEST_F(CastOthersCardsTest, NothingIsCastWithoutAPermissionOfOnesOwnForThatVeryCard)
{
    startGame();
    Server_Card *study = place(b, "Test Study", ZoneNames::EXILE);
    Server_Card *other = place(b, "Test Bear", ZoneNames::EXILE);
    const auto castCommand = [&](const Server_Player *caster, Server_Card *card) {
        return moveCommand(b, ZoneNames::EXILE, {card}, caster, ZoneNames::STACK);
    };
    expectRefused(a, castCommand(a, study)); // no permission at all
    grant(a, study);
    expectRefused(c, castCommand(c, study)); // somebody else's permission
    expectRefused(a, castCommand(c, study)); // not onto another player's stack
    expectRefused(a, castCommand(a, other)); // another card beside it
    grant(a, other);
    expectRefused(a, moveCommand(b, ZoneNames::EXILE, {study, other}, a, ZoneNames::STACK)); // one card at a time
    for (const char *to : {ZoneNames::HAND, ZoneNames::DECK, ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::TABLE}) {
        expectRefused(a, moveCommand(b, ZoneNames::EXILE, {study}, a, to));
        expectRefused(a, moveCommand(b, ZoneNames::EXILE, {study}, b, to));
    }
    GameCommand faceDown = castCommand(a, study);
    faceDown.MutableExtension(Command_MoveCard::ext)->mutable_cards_to_move()->mutable_card(0)->set_face_down(true);
    expectRefused(a, faceDown);
    EXPECT_EQ(cast(a, b, study), Response::RespOk);
}

TEST_F(CastOthersCardsTest, AnExpiredOrUsedPermissionAndAutomationOffAreRefused)
{
    startGame();
    Server_Card *study = place(b, "Test Study", ZoneNames::EXILE);
    Server_Card *bear = place(b, "Test Bear", ZoneNames::EXILE);
    const int group = game->getPlayBook().newLimitGroup(); // MayPlayLimit$ 1 over both cards
    grant(a, study, group);
    grant(a, bear, group);
    ASSERT_EQ(cast(a, b, study), Response::RespOk);
    expectRefused(a, moveCommand(b, ZoneNames::EXILE, {bear}, a, ZoneNames::STACK));

    Server_Card *late = place(c, "Test Study", ZoneNames::EXILE);
    grant(a, late);
    GameCommand next;
    next.MutableExtension(Command_NextTurn::ext);
    ASSERT_EQ(send(a, next), Response::RespOk);
    expectRefused(a, moveCommand(c, ZoneNames::EXILE, {late}, a, ZoneNames::STACK));

    delete game;
    game = nullptr;
    startGame(false);
    study = place(b, "Test Study", ZoneNames::EXILE);
    grant(a, study);
    expectRefused(a, moveCommand(b, ZoneNames::EXILE, {study}, a, ZoneNames::STACK));
}

TEST_F(CastOthersCardsTest, AFaceDownCardIsRefusedAndNeverNamed)
{
    startGame();
    Server_Card *study = place(b, "Test Study", ZoneNames::EXILE, true);
    ASSERT_TRUE(study->getFaceDown());
    grant(a, study); // even if something listed it
    for (auto *ui : uis) {
        ui->seen.clear();
    }
    expectRefused(a, moveCommand(b, ZoneNames::EXILE, {study}, a, ZoneNames::STACK));
    for (const auto *ui : uis) {
        EXPECT_EQ(ui->seen.find("Test Study"), std::string::npos);
    }
}

TEST_F(CastOthersCardsTest, TakingTheCastBackRestoresTheCardThePaymentAndThePermissionsAtOnce)
{
    startGame();
    Server_Card *bear = place(b, "Test Bear", ZoneNames::EXILE);
    Server_Card *study = place(b, "Test Study", ZoneNames::EXILE);
    const int group = game->getPlayBook().newLimitGroup();
    grant(a, bear, group);
    grant(a, study, group);
    Server_Card *host = place(a, "Test Bear", ZoneNames::TABLE);
    EffectStatic link; // CHANGEZONE-DURATION: the bear is exiled until this host leaves
    link.controllerId = a->getPlayerId();
    link.sourcePlayerId = a->getPlayerId();
    link.sourceCardId = host->getId();
    link.sourceCard = host;
    link.exileLink = true;
    link.duration = serverrules::Duration::permanent();
    link.remembered.append({bear, bear->getId(), ZoneNames::EXILE});
    game->addEffectStatic(link);
    counter(a, "g")->setCount(1);
    const int position = int(zone(b, ZoneNames::EXILE)->getCards().indexOf(bear));

    for (int round = 0; round < 2; ++round) { // twice: the permission that came back is a real one
        ASSERT_EQ(cast(a, b, bear), Response::RespOk);
        ASSERT_EQ(pay(a, bear), Response::RespOk) << uis[0]->reasons.toStdString();
        ASSERT_EQ(counter(a, "g")->getCount(), 0) << uis[0]->reasons.toStdString();
        EXPECT_TRUE(permitted(a).isEmpty());
        EXPECT_TRUE(game->getEffectStatics().isEmpty());

        ASSERT_EQ(move(a, a, ZoneNames::STACK, bear, b, ZoneNames::EXILE), Response::RespOk);
        EXPECT_EQ(zone(b, ZoneNames::EXILE)->getCards().indexOf(bear), position);
        EXPECT_TRUE(bear->getAnnotation().isEmpty()) << bear->getAnnotation().toStdString();
        EXPECT_EQ(counter(a, "g")->getCount(), 1) << "the payment is refunded";
        EXPECT_EQ(permitted(a).size(), 2) << "the limited permission is whole again";
        EXPECT_TRUE(permitted(a).contains(bear->getId()));
        ASSERT_EQ(game->getEffectStatics().size(), 1) << "still exiled until the host leaves";
        EXPECT_EQ(game->getEffectStatics().first().remembered.first().cardId, bear->getId());
        expectStackIs({});
    }
}

TEST_F(CastOthersCardsTest, OnlyTheCastItselfCanBeTakenBack)
{
    startGame();
    Server_Card *study = place(b, "Test Study", ZoneNames::EXILE);
    grant(a, study);
    Server_Card *own = place(a, "Test Study", ZoneNames::STACK);
    expectRefused(a, moveCommand(a, ZoneNames::STACK, {own}, b, ZoneNames::EXILE)); // never came from there
    ASSERT_EQ(cast(a, b, study), Response::RespOk);
    for (const char *to : {ZoneNames::HAND, ZoneNames::DECK, ZoneNames::GRAVE}) {
        expectRefused(a, moveCommand(a, ZoneNames::STACK, {study}, b, to));
    }
    expectRefused(a, moveCommand(a, ZoneNames::STACK, {study}, c, ZoneNames::EXILE));
    expectRefused(b, moveCommand(a, ZoneNames::STACK, {study}, b, ZoneNames::EXILE));
    expectRefused(a, moveCommand(a, ZoneNames::STACK, {study, own}, b, ZoneNames::EXILE));

    // Once it has been somewhere else it is another object.
    ASSERT_EQ(move(a, a, ZoneNames::STACK, study, a, ZoneNames::EXILE), Response::RespOk);
    ASSERT_EQ(move(a, a, ZoneNames::EXILE, study, a, ZoneNames::STACK), Response::RespOk);
    expectRefused(a, moveCommand(a, ZoneNames::STACK, {study}, b, ZoneNames::EXILE));
}

TEST_F(CastOthersCardsTest, AnOlderPaymentIsUndoneFirstOrTheTakeBackIsRefused)
{
    startGame();
    Server_Card *study = place(b, "Test Study", ZoneNames::EXILE);
    grant(a, study);
    Server_Card *own = place(a, "Test Study", ZoneNames::STACK);
    ASSERT_EQ(cast(a, b, study), Response::RespOk);
    counter(a, "u")->setCount(2);
    ASSERT_EQ(pay(a, study), Response::RespOk);
    ASSERT_EQ(pay(a, own), Response::RespOk);
    ASSERT_EQ(counter(a, "u")->getCount(), 0) << uis[0]->reasons.toStdString();
    expectRefused(a, moveCommand(a, ZoneNames::STACK, {study}, b, ZoneNames::EXILE));
    GameCommand undo;
    undo.MutableExtension(Command_UndoMana::ext);
    ASSERT_EQ(send(a, undo), Response::RespOk);
    ASSERT_EQ(move(a, a, ZoneNames::STACK, study, b, ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(counter(a, "u")->getCount(), 2);
}

TEST_F(CastOthersCardsTest, ALandPlayedByPermissionIsTheirsAndCountsAsTheirLandPlay)
{
    startGame();
    Server_Card *first = place(b, "Forest", ZoneNames::EXILE);
    Server_Card *second = place(b, "Forest", ZoneNames::EXILE);
    expectRefused(a, moveCommand(b, ZoneNames::EXILE, {first}, a, ZoneNames::TABLE));
    grant(a, first);
    grant(a, second);
    expectRefused(a, moveCommand(b, ZoneNames::EXILE, {first}, a, ZoneNames::STACK)); // a land is never cast
    ASSERT_EQ(move(a, b, ZoneNames::EXILE, first, a, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(first->getZone(), zone(a, ZoneNames::TABLE));
    EXPECT_TRUE(first->getAnnotation().contains("Owner: " + QString::fromStdString(b->getUserInfo()->name())));
    EXPECT_EQ(game->getTurnHistory()->landPlays.value(a->getPlayerId(), 0), 1);
    EXPECT_FALSE(uis[0]->notices.contains(Event_GameLogNotice::LAND_PLAY_LIMIT));
    ASSERT_EQ(move(a, b, ZoneNames::EXILE, second, a, ZoneNames::TABLE), Response::RespOk); // advisory, never refused
    EXPECT_EQ(game->getTurnHistory()->landPlays.value(a->getPlayerId(), 0), 2);
    EXPECT_TRUE(uis[0]->notices.contains(Event_GameLogNotice::LAND_PLAY_LIMIT));
}

TEST_F(CastOthersCardsTest, CastingAnothersCardCountsAsACastAndSetsOffCastTriggers)
{
    startGame();
    place(a, "Test Gainer", ZoneNames::TABLE);
    Server_Card *study = place(b, "Test Study", ZoneNames::EXILE);
    grant(a, study);
    const auto offers = [&]() {
        int n = 0;
        for (const Server_Card *card : zone(a, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger();
        }
        return n;
    };
    ASSERT_TRUE(game->getTurnHistory()->casts.isEmpty());
    ASSERT_EQ(cast(a, b, study), Response::RespOk);
    ASSERT_EQ(game->getTurnHistory()->casts.size(), 1) << "the cast is in the history (and counts for storm)";
    EXPECT_EQ(game->getTurnHistory()->casts.first().casterId, a->getPlayerId());
    EXPECT_EQ(offers(), 1) << "whenever you cast fires for the caster";
}

TEST_F(CastOthersCardsTest, TakingTheCastBackWithdrawsItsTriggersAndHistory)
{
    startGame();
    place(a, "Test Gainer", ZoneNames::TABLE);
    Server_Card *study = place(b, "Test Study", ZoneNames::EXILE);
    grant(a, study);
    ASSERT_EQ(cast(a, b, study), Response::RespOk);
    ASSERT_EQ(move(a, a, ZoneNames::STACK, study, b, ZoneNames::EXILE), Response::RespOk);
    EXPECT_TRUE(game->getTurnHistory()->casts.isEmpty());
    for (const Server_Card *card : zone(a, ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(card->isOfferedTrigger());
    }
    expectStackIs({});
}

TEST_F(CastOthersCardsTest, APermanentStaticsLimitIsGivenBackWithTheTakeBack)
{
    startGame();
    place(a, "Test Vault", ZoneNames::TABLE);
    Server_Card *study = place(b, "Test Study", ZoneNames::EXILE);
    Server_Card *bear = place(b, "Test Bear", ZoneNames::EXILE);
    ASSERT_EQ(permitted(a).size(), 2);
    ASSERT_EQ(cast(a, b, study), Response::RespOk);
    EXPECT_TRUE(permitted(a).isEmpty());
    ASSERT_EQ(move(a, a, ZoneNames::STACK, study, b, ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(permitted(a).size(), 2) << "the take-back also gives the limit back";
    ASSERT_EQ(cast(a, b, bear), Response::RespOk);
}

TEST_F(CastOthersCardsTest, ACastThatAnotherCastCameAfterIsNotTakenBack)
{
    startGame();
    Server_Card *study = place(b, "Test Study", ZoneNames::EXILE);
    grant(a, study);
    Server_Card *own = place(a, "Test Study", ZoneNames::HAND);
    ASSERT_EQ(cast(a, b, study), Response::RespOk);
    ASSERT_EQ(move(a, a, ZoneNames::HAND, own, a, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(game->getTurnHistory()->casts.size(), 2);
    expectRefused(a, moveCommand(a, ZoneNames::STACK, {study}, b, ZoneNames::EXILE)); // its storm count was read
    ASSERT_EQ(move(a, a, ZoneNames::STACK, own, a, ZoneNames::HAND), Response::RespOk);
}

TEST_F(CastOthersCardsTest, ALandPlayCanBeTakenBackOrIsRefusedWholly)
{
    startGame();
    Server_Card *first = place(b, "Forest", ZoneNames::EXILE);
    grant(a, first);
    Server_Card *other = place(b, "Forest", ZoneNames::EXILE);
    const int position = int(zone(b, ZoneNames::EXILE)->getCards().indexOf(first));
    for (int round = 0; round < 2; ++round) { // twice: the permission that came back is a real one
        ASSERT_EQ(move(a, b, ZoneNames::EXILE, first, a, ZoneNames::TABLE), Response::RespOk);
        ASSERT_EQ(game->getTurnHistory()->landPlays.value(a->getPlayerId(), 0), 1);
        ASSERT_EQ(move(a, a, ZoneNames::TABLE, first, b, ZoneNames::EXILE), Response::RespOk);
        EXPECT_EQ(first->getZone(), zone(b, ZoneNames::EXILE));
        EXPECT_EQ(zone(b, ZoneNames::EXILE)->getCards().indexOf(first), position);
        EXPECT_EQ(game->getTurnHistory()->landPlays.value(a->getPlayerId(), 0), 0) << "the land play is given back";
        EXPECT_TRUE(permitted(a).contains(first->getId()));
    }

    // Only the latest land play is taken back, so the count stays exact.
    grant(a, other);
    ASSERT_EQ(move(a, b, ZoneNames::EXILE, first, a, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(move(a, b, ZoneNames::EXILE, other, a, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(move(a, a, ZoneNames::TABLE, other, b, ZoneNames::EXILE), Response::RespOk);
    ASSERT_EQ(move(a, a, ZoneNames::TABLE, first, b, ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(game->getTurnHistory()->landPlays.value(a->getPlayerId(), 0), 0);
    EXPECT_TRUE(permitted(a).contains(first->getId()));

    // Out of order it is refused, changing nothing: the count would no longer be exact.
    ASSERT_EQ(move(a, b, ZoneNames::EXILE, first, a, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(move(a, b, ZoneNames::EXILE, other, a, ZoneNames::TABLE), Response::RespOk);
    expectRefused(a, moveCommand(a, ZoneNames::TABLE, {first}, b, ZoneNames::EXILE));
    EXPECT_EQ(first->getZone(), zone(a, ZoneNames::TABLE));
    EXPECT_EQ(game->getTurnHistory()->landPlays.value(a->getPlayerId(), 0), 2);
}

TEST_F(CastOthersCardsTest, ALandThatSomethingCameOfIsNotTakenBack)
{
    startGame();
    Server_Card *land = place(b, "Forest", ZoneNames::EXILE);
    grant(a, land);
    ASSERT_EQ(move(a, b, ZoneNames::EXILE, land, a, ZoneNames::TABLE), Response::RespOk);
    land->setTapped(true); // tapped: taking it back could keep its mana
    expectRefused(a, moveCommand(a, ZoneNames::TABLE, {land}, b, ZoneNames::EXILE));
    EXPECT_EQ(land->getZone(), zone(a, ZoneNames::TABLE));
    EXPECT_EQ(game->getTurnHistory()->landPlays.value(a->getPlayerId(), 0), 1);
    EXPECT_FALSE(permitted(a).contains(land->getId())) << "a refusal gives nothing back";
    land->setTapped(false);
    ASSERT_TRUE(land->setCounterByType("charge", 1));
    expectRefused(a, moveCommand(a, ZoneNames::TABLE, {land}, b, ZoneNames::EXILE));
    ASSERT_TRUE(land->setCounterByType("charge", 0));

    // Mana made from it, then untapped by hand: the mana stays, so the play is not taken back.
    GameCommand tap;
    auto *tapFor = tap.MutableExtension(Command_TapForMana::ext);
    tapFor->set_card_id(land->getId());
    tapFor->set_ability_index(0);
    ASSERT_EQ(send(a, tap), Response::RespOk) << uis[0]->reasons.toStdString();
    land->setTapped(false);
    expectRefused(a, moveCommand(a, ZoneNames::TABLE, {land}, b, ZoneNames::EXILE));
    EXPECT_EQ(land->getZone(), zone(a, ZoneNames::TABLE));

    // A land from an earlier turn is not taken back: that turn's land play and triggers are gone with it.
    GameCommand next;
    next.MutableExtension(Command_NextTurn::ext);
    ASSERT_EQ(send(a, next), Response::RespOk);
    expectRefused(a, moveCommand(a, ZoneNames::TABLE, {land}, b, ZoneNames::EXILE));
    EXPECT_EQ(land->getZone(), zone(a, ZoneNames::TABLE));
}

TEST_F(CastOthersCardsTest, ACastFromAnEarlierTurnIsNotTakenBack)
{
    startGame();
    Server_Card *study = place(b, "Test Study", ZoneNames::EXILE);
    grant(a, study);
    ASSERT_EQ(cast(a, b, study), Response::RespOk);
    GameCommand next;
    next.MutableExtension(Command_NextTurn::ext);
    ASSERT_EQ(send(a, next), Response::RespOk);
    ASSERT_EQ(study->getZone(), zone(a, ZoneNames::STACK));
    expectRefused(a, moveCommand(a, ZoneNames::STACK, {study}, b, ZoneNames::EXILE));
}

TEST_F(CastOthersCardsTest, APaymentWithoutManaThatIsNoLongerTheLatestIsUndoneFirst)
{
    startGame();
    Server_Card *trinket = place(b, "Test Trinket", ZoneNames::EXILE);
    grant(a, trinket);
    Server_Card *own = place(a, "Test Study", ZoneNames::STACK);
    ASSERT_EQ(cast(a, b, trinket), Response::RespOk);
    ASSERT_EQ(pay(a, trinket), Response::RespOk) << uis[0]->reasons.toStdString(); // a zero cost, paid
    counter(a, "u")->setCount(1);
    ASSERT_EQ(pay(a, own), Response::RespOk);
    expectRefused(a, moveCommand(a, ZoneNames::STACK, {trinket}, b, ZoneNames::EXILE));
    EXPECT_EQ(trinket->getZone(), zone(a, ZoneNames::STACK));
    GameCommand undo;
    undo.MutableExtension(Command_UndoMana::ext);
    ASSERT_EQ(send(a, undo), Response::RespOk);
    ASSERT_EQ(move(a, a, ZoneNames::STACK, trinket, b, ZoneNames::EXILE), Response::RespOk);
}

int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
