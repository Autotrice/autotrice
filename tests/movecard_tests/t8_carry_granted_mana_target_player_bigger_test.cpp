// Bigger on the Inside: a granted `AB$ Mana | ValidTgts$ Player | Defined$ Targeted` with a cascade-granting Effect.
// Scripts are copied shapes in Forge syntax.

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

using namespace rules;

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
const char *kBigger =
    "Name:Test Bigger\nManaCost:3 R G\nTypes:Enchantment Aura\nK:Enchant:Artifact,Land:artifact or land\n"
    "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Permanent | AddAbility$ ABMana\n"
    "SVar:ABMana:AB$ Mana | Cost$ T | Defined$ Targeted | ValidTgts$ Player | Produced$ Any | Amount$ 2 | "
    "SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | StaticAbilities$ GrantCascade | EffectOwner$ Targeted | ForgetOnCast$ Card.YouCtrl\n"
    "SVar:GrantCascade:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Cascade | "
    "Description$ The next spell you cast this turn has cascade.\n";

QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.vetoReasons + s.abilities.value(0).reasons;
}
} // namespace

TEST(BiggerOnTheInside, GrantedTargetedManaWithCascadeEffectIsSupported)
{
    EXPECT_EQ(reasonsOf(QString::fromLatin1(kBigger)), QStringList());
}

TEST(BiggerOnTheInside, DefinedTargetedStillNeedsAPlayerTarget)
{
    QString text = QString::fromLatin1(kBigger);
    text.replace(QStringLiteral("ValidTgts$ Player"), QStringLiteral("ValidTgts$ Creature"));
    EXPECT_FALSE(reasonsOf(text).isEmpty());
}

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

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Bigger", "main");
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Meadow", "main");
    }
    deck.addCard("Test Spell", "main");
    deck.addCard("Test Spell", "main");
    return deck.writeToString_Native().toStdString();
}

class BiggerServerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("bigger", QString::fromLatin1(kBigger));
        server.library.addScript("meadow", "Name:Test Meadow\nTypes:Land\n");
        server.library.addScript("spell", "Name:Test Spell\nManaCost:2\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n");
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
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

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    static Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
                return table->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A real cast: the named card goes deck -> hand, then Command_MoveCard hand -> stack (sets off cast triggers).
    Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        Server_Card *card = nullptr;
        for (int i = 0; i < deck->getCards().size() && !card; ++i) {
            if (deck->getCards()[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage moveEvents;
                EXPECT_EQ(player->moveCard(moveEvents, deck, {&move}, hand, 0, 0), Response::RespOk);
                card = hand->getCards().last();
            }
        }
        if (!card) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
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
        ges.sendToGame(game);
        return card;
    }

    static int offersOn(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? card->getOfferCount() : 0;
        }
        return n;
    }

    static bool hasCascadeGrant(Server_Game *game, int controllerId)
    {
        for (const EffectStatic &entry : game->getEffectStatics()) {
            if (entry.statics.contains(QStringLiteral("GrantCascade")) && entry.controllerId == controllerId) {
                return true;
            }
        }
        return false;
    }

    static int pool(Server_Player *player, QChar letter)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        return id >= 0 ? player->getCounters().value(id)->getCount() : -1;
    }
};
} // namespace

TEST_F(BiggerServerTest, TargetPlayerPicksTheColorGetsTheManaAndTheCascade)
{
    Server_Card *land = put(players[0], "Test Meadow");
    Server_Card *aura = put(players[0], "Test Bigger");
    ASSERT_NE(land, nullptr);
    ASSERT_NE(aura, nullptr);
    ResponseContainer rc(0);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(aura->getId());
    attach.set_target_player_id(players[0]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(land->getId());
    GameEventStorage attachEvents;
    ASSERT_EQ(players[0]->cmdAttachCard(attach, rc, attachEvents), Response::RespOk);

    Command_ActivateAbility activate;
    activate.set_card_id(land->getId());
    activate.set_ability_key(
        QStringLiteral("G:%1:%2:ABMana").arg(players[0]->getPlayerId()).arg(aura->getId()).toStdString());
    GameEventStorage activateEvents;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activateEvents), Response::RespOk);
    Server_Card *token = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(token->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    GameEventStorage arrowEvents;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);

    Command_ResolveCard resolve;
    resolve.set_card_id(token->getId());
    GameEventStorage resolveEvents;
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, resolveEvents), Response::RespOk);
    for (const auto *item : resolveEvents.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            EXPECT_NE(event.GetExtension(Event_GameLogNotice::ext).notice_type(), Event_GameLogNotice::RESOLVE_REFUSED)
                << event.GetExtension(Event_GameLogNotice::ext).reason();
        }
    }

    // The target player, not the caster, is asked for the color.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    Command_PromptResponse answer;
    answer.set_prompt_id(game->getPendingResolve()->promptId);
    answer.add_option(3); // R
    GameEventStorage answerEvents;
    ASSERT_EQ(players[1]->cmdPromptResponse(answer, rc, answerEvents), Response::RespOk);

    EXPECT_EQ(pool(players[1], 'R'), 2);
    EXPECT_EQ(pool(players[0], 'R'), 0);
    // Their next spell has cascade: the Effect is in force, owned by the target player.
    bool cascadeForTarget = false;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        cascadeForTarget = cascadeForTarget || (entry.statics.contains(QStringLiteral("GrantCascade")) &&
                                                entry.controllerId == players[1]->getPlayerId());
    }
    EXPECT_TRUE(cascadeForTarget);

    // The target player really casts a spell: the granted Cascade is offered, resolves, and the cast forgets the grant.
    const int ownOffersBefore = offersOn(players[0]);
    Server_Card *spell = cast(players[1], "Test Spell");
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(offersOn(players[1]), 1) << "the granted Cascade is offered to the caster";
    EXPECT_EQ(offersOn(players[0]), ownOffersBefore) << "the enchanted permanent's controller is not offered it";
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[1]->getZones().value(ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    Command_ResolveCard resolveOffer;
    resolveOffer.set_card_id(offer->getId());
    GameEventStorage offerEvents;
    const auto offerCode = players[1]->cmdResolveCard(resolveOffer, rc, offerEvents);
    ASSERT_EQ(offerCode, Response::RespOk);
    bool cascaded = false; // the Cascade ran: it exiled from the caster's library
    for (const auto *item : offerEvents.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        cascaded = cascaded || (event.HasExtension(Event_GameLogNotice::ext) &&
                                QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason())
                                    .contains(QStringLiteral("exiled")));
    }
    EXPECT_TRUE(cascaded);
    for (const auto *item : offerEvents.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            EXPECT_NE(event.GetExtension(Event_GameLogNotice::ext).notice_type(), Event_GameLogNotice::RESOLVE_REFUSED)
                << event.GetExtension(Event_GameLogNotice::ext).reason();
        }
    }
    EXPECT_EQ(offersOn(players[1]), 0) << "the offer was consumed";

    // ForgetOnCast: once that spell is cast and gone, the grant is removed and the next spell gets no Cascade.
    Command_ResolveCard resolveSpell;
    resolveSpell.set_card_id(spell->getId());
    GameEventStorage spellEvents;
    ASSERT_EQ(players[1]->cmdResolveCard(resolveSpell, rc, spellEvents), Response::RespOk);
    EXPECT_FALSE(hasCascadeGrant(game, players[1]->getPlayerId()));
    ASSERT_NE(cast(players[1], "Test Spell"), nullptr);
    EXPECT_EQ(offersOn(players[1]), 0) << "the grant was forgotten on the first cast";
}
