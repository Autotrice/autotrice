/** @file t8_kw_cipher_test.cpp
 *  @brief Cipher keyword slice: K:Cipher on a spell expands into the encode trigger (the Haunt link to a creature the
 *         caster controls) and the combat-damage trigger the exiled card runs. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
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

// Made-up cards in Forge syntax.
const char *kScripts[][2] = {
    {"cipher_spell", "Name:Test Cipher\nManaCost:1 U\nTypes:Sorcery\nK:Cipher\n"
                     "A:SP$ GainLife | Cost$ 1 U | Defined$ You | LifeAmount$ 3\n"},
    {"cipher_creature", "Name:Test Cipher Creature\nManaCost:1 U\nTypes:Creature Bear\nPT:2/2\nK:Cipher\n"},
    {"cipher_removal", "Name:Test Cipher Removal\nManaCost:B\nTypes:Sorcery\nK:Cipher\n"
                       "A:SP$ Destroy | ValidTgts$ Creature\n"},
    {"counterspell", "Name:Test Counterspell\nManaCost:U U\nTypes:Instant\n"
                     "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"mind_aura", "Name:Test Mind Aura\nManaCost:3 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                  "S:Mode$ Continuous | AffectedDefined$ Enchanted | GainControl$ You\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Cipher", "Test Bear"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (const char *name : {"Test Cipher Removal", "Test Counterspell"}) {
        for (int i = 0; i < 2; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Mind Aura", "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CipherTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    void startGame()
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
                          .automateCardEffects = true};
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0),
                      Response::RespOk);
            for (Server_Card *moved : zone(player, to)->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts @p name onto @p player's hand and moves it onto the battlefield by a game command, so its enters
    /// triggers are offered.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCard(card->getId());
    }

    void settle()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
        ges.sendToGame(game);
    }

    void attach(Server_Player *player, Server_Card *aura, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdAttachCard(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        settle();
    }

    /// Moves @p card from its controller's battlefield to the graveyard by a game command, offering its dies
    /// triggers.
    static void die(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::TABLE);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::GRAVE);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(from->getZone()->getName().toStdString());
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Resolves @p card as a game command, so the zone changes it makes offer their triggers.
    static Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Answers the optional-cast prompt the resolve is waiting on.
    void answerPrompt(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer promptRc(0);
        ASSERT_EQ(player->cmdPromptResponse(response, promptRc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// The haunt links the game holds as (haunted card id, exiled card).
    static QList<QPair<int, const Server_Card *>> hauntLinks(const Server_Game *game)
    {
        QList<QPair<int, const Server_Card *>> result;
        for (const EffectStatic &entry : game->getEffectStatics()) {
            if (!entry.hauntLink || entry.remembered.isEmpty()) {
                continue;
            }
            result.append({entry.sourceCardId, entry.remembered.first().card});
        }
        return result;
    }
};

} // namespace

TEST(T8CipherScript, ExpandsIntoEncodeAndCombatDamageTriggers)
{
    rules::CardScriptLibrary library;
    library.addScript("cipher_spell", kScripts[0][1]);
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[0][1]));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 2);
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Origin")), QStringLiteral("Stack"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("SpellResolved")), QStringLiteral("True"));
    EXPECT_EQ(face.triggers[1].param(QStringLiteral("ValidSource")), QStringLiteral("Creature.HauntedBy"));
    EXPECT_EQ(face.triggers[1].param(QStringLiteral("TriggerZones")), QStringLiteral("Exile"));
    EXPECT_TRUE(face.svars.value(QStringLiteral("CipherExile")).contains(QStringLiteral("Haunting$ True")));
    EXPECT_TRUE(face.svars.value(QStringLiteral("CipherCast")).contains(QStringLiteral("CopyCard$ True")));
    EXPECT_TRUE(face.svars.value(QStringLiteral("CipherCast"))
                    .contains(QStringLiteral("Controller$ TriggeredSourceController")));
}

TEST(T8CipherScript, EncodingIsUntargetedAndOptionalAndTheCastGoesToTheCreaturesController)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[0][1]));
    const rules::CardFace &face = script.faces[0];
    const QString encode = face.svars.value(QStringLiteral("CipherExile"));
    EXPECT_FALSE(encode.contains(QStringLiteral("ValidTgts")));
    EXPECT_TRUE(encode.contains(QStringLiteral("Optional$ True")));
    const rules::TriggerSpec cast = rules::TriggerSpec::parse(face.triggers[1]);
    EXPECT_TRUE(cast.unsupported.isEmpty()) << cast.unsupported.join(",").toStdString();
    EXPECT_EQ(cast.optionalDecider, rules::TriggerSpec::TriggerPlayer::TriggeredSourceController);
}

TEST(T8CipherScript, ASpellCipherIsSupportedAndACreatureCipherStaysManual)
{
    const rules::CardScript spell = rules::CardScript::parse(QString::fromUtf8(kScripts[0][1]));
    const rules::FaceSupport ok = rules::checkSupport(spell.faces[0]);
    ASSERT_FALSE(ok.keywordLines.isEmpty());
    for (const auto &ability : ok.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString();
    }
    EXPECT_TRUE(ok.keywordLines.first().reasons.isEmpty()) << ok.keywordLines.first().reasons.join(",").toStdString();
    const rules::CardScript creature = rules::CardScript::parse(QString::fromUtf8(kScripts[1][1]));
    const rules::FaceSupport bad = rules::checkSupport(creature.faces[0]);
    ASSERT_FALSE(bad.keywordLines.isEmpty());
    EXPECT_TRUE(bad.keywordLines.first().reasons.contains(QStringLiteral("keyword:Cipher.shape")));
}

TEST_F(CipherTest, ResolvingTheSpellOffersTheEncodeAndTheLinkNamesTheCreature)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    put(players[0], QStringLiteral("Test Cipher"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Test Cipher"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 3);

    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr) << "the resolved spell offers the encode";
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    answerPrompt(players[0], 0); // yes, encode
    answerPrompt(players[0], 0); // the creature
    ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    const auto links = hauntLinks(game);
    ASSERT_EQ(links.size(), 1);
    EXPECT_EQ(links.first().first, bear->getId());
}

TEST_F(CipherTest, EncodingIsOptionalAndTheControllerMayDecline)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    put(players[0], QStringLiteral("Test Cipher"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Test Cipher"), ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << "no target arrow is needed to encode";
    answerPrompt(players[0], 1); // no
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_TRUE(hauntLinks(game).isEmpty());
}

TEST_F(CipherTest, ACounteredSpellOffersNoEncode)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear")), nullptr);
    put(players[0], QStringLiteral("Test Cipher"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Test Cipher"), ZoneNames::STACK);
    Server_Card *counter = put(players[0], QStringLiteral("Test Counterspell"), ZoneNames::STACK);
    ASSERT_TRUE(spell && counter);
    ASSERT_EQ(arrow(players[0], counter, spell), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], counter, ges), Response::RespOk);
    EXPECT_EQ(offerOn(players[0]), nullptr) << "a countered Cipher spell offers no encode";
    EXPECT_TRUE(hauntLinks(game).isEmpty());
}

TEST_F(CipherTest, AFizzledSpellOffersNoEncode)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    put(players[0], QStringLiteral("Test Cipher Removal"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Test Cipher Removal"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    die(players[0], bear); // every target is gone when the spell resolves
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(offerOn(players[0]), nullptr) << "a fizzled Cipher spell offers no encode";
    EXPECT_TRUE(hauntLinks(game).isEmpty());
}

TEST_F(CipherTest, WithNoCreatureTheSpellStaysInTheGraveyardAndAsksNothing)
{
    startGame();
    put(players[0], QStringLiteral("Test Cipher"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Test Cipher"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr) << "the resolved spell offers the encode";
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the may is skipped when no creature can be picked";
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_TRUE(hauntLinks(game).isEmpty());
}

// #3975 / #4367: a phased-out creature is not on the battlefield (CR 702.26b), so it is not offered as a Cipher host.
TEST_F(CipherTest, APhasedOutCreatureIsNotOfferedAsAHost)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    bear->setPhasedOut(true);
    put(players[0], QStringLiteral("Test Cipher"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Test Cipher"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr) << "the resolved spell offers the encode";
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no host is offered, so the may is skipped";
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_TRUE(hauntLinks(game).isEmpty());
}

TEST_F(CipherTest, TheEncodedCreatureDealingCombatDamageToAPlayerOffersAFreeCopy)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    put(players[0], QStringLiteral("Test Cipher"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Test Cipher"), ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    Server_Card *encode = offerOn(players[0]);
    ASSERT_NE(encode, nullptr);
    GameEventStorage encodeGes;
    ASSERT_EQ(resolve(players[0], encode, encodeGes), Response::RespOk);
    answerPrompt(players[0], 0); // yes, encode
    answerPrompt(players[0], 0); // the creature
    ASSERT_EQ(hauntLinks(game).size(), 1);

    game->setActivePhase(5); // declare attackers
    Command_DeclareAttacker attack;
    attack.set_card_id(bear->getId());
    attack.set_defender_player_id(players[1]->getPlayerId());
    attack.set_defender_card_id(-1);
    GameEventStorage attackGes;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, attackGes), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    GameEventStorage confirmGes;
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, confirmGes), Response::RespOk);
    game->setActivePhase(6); // declare blockers
    Command_ConfirmCombat blocks;
    blocks.set_step(Command_ConfirmCombat::BLOCKERS);
    GameEventStorage blockGes;
    ASSERT_EQ(players[1]->cmdConfirmCombat(blocks, rc, blockGes), Response::RespOk);
    Command_DealCombatDamage deal;
    GameEventStorage dealGes;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc, dealGes), Response::RespOk);
    dealGes.sendToGame(game);

    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    Server_Card *castOffer = offerOn(players[0]);
    ASSERT_NE(castOffer, nullptr) << "the encoded card's trigger is offered";
    GameEventStorage castGes;
    ASSERT_EQ(resolve(players[0], castOffer, castGes), Response::RespOk);
    answerPrompt(players[0], 0);
    int copies = 0;
    for (const Server_Card *onStack : zone(players[0], ZoneNames::STACK)->getCards()) {
        copies += onStack->getName() == QStringLiteral("Test Cipher") && !onStack->isOfferedTrigger();
    }
    EXPECT_EQ(copies, 1) << "a copy of the encoded card is cast";
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1) << "the encoded card stays in exile";
}

TEST_F(CipherTest, AStolenEncodedCreatureLetsItsNewControllerCastTheCopy)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    put(players[0], QStringLiteral("Test Cipher"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Test Cipher"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    Server_Card *encode = offerOn(players[0]);
    ASSERT_NE(encode, nullptr);
    GameEventStorage encodeGes;
    ASSERT_EQ(resolve(players[0], encode, encodeGes), Response::RespOk);
    answerPrompt(players[0], 0); // yes, encode
    answerPrompt(players[0], 0); // the creature
    ASSERT_EQ(hauntLinks(game).size(), 1);

    Server_Card *aura = put(players[1], QStringLiteral("Test Mind Aura"));
    ASSERT_NE(aura, nullptr);
    attach(players[1], aura, bear);
    ASSERT_EQ(bear->getZone()->getPlayer(), players[1]) << "player 1 now controls the encoded creature";

    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    game->setActivePhase(5); // declare attackers
    Command_DeclareAttacker attack;
    attack.set_card_id(bear->getId());
    attack.set_defender_player_id(players[0]->getPlayerId());
    attack.set_defender_card_id(-1);
    GameEventStorage attackGes;
    ASSERT_EQ(players[1]->cmdDeclareAttacker(attack, rc, attackGes), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    GameEventStorage confirmGes;
    ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, confirmGes), Response::RespOk);
    game->setActivePhase(6); // declare blockers
    Command_ConfirmCombat blocks;
    blocks.set_step(Command_ConfirmCombat::BLOCKERS);
    GameEventStorage blockGes;
    ASSERT_EQ(players[0]->cmdConfirmCombat(blocks, rc, blockGes), Response::RespOk);
    const int lifeBeforeCombat = players[0]->getLifeTotal();
    Command_DealCombatDamage deal;
    GameEventStorage dealGes;
    ASSERT_EQ(players[1]->cmdDealCombatDamage(deal, rc, dealGes), Response::RespOk);
    dealGes.sendToGame(game);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBeforeCombat - 2);

    Server_Card *castOffer = offerOn(players[1]);
    ASSERT_NE(castOffer, nullptr) << "the encoded creature's controller holds the offer";
    EXPECT_EQ(offerOn(players[0]), nullptr) << "the exiled card's owner does not hold it";
    EXPECT_EQ(castOffer->getOfferedEvent().abilityController, players[0]->getPlayerId());
    EXPECT_EQ(castOffer->getOfferedEvent().damageSourceController, players[1]->getPlayerId());
    GameEventStorage castGes;
    ASSERT_EQ(resolve(players[1], castOffer, castGes), Response::RespOk);
    answerPrompt(players[1], 0);
    int copiesOnB = 0;
    for (const Server_Card *onStack : zone(players[1], ZoneNames::STACK)->getCards()) {
        copiesOnB += onStack->getName() == QStringLiteral("Test Cipher") && !onStack->isOfferedTrigger();
    }
    int copiesOnA = 0;
    for (const Server_Card *onStack : zone(players[0], ZoneNames::STACK)->getCards()) {
        copiesOnA += onStack->getName() == QStringLiteral("Test Cipher") && !onStack->isOfferedTrigger();
    }
    EXPECT_EQ(copiesOnB, 1) << "the copy is cast on the creature controller's stack";
    EXPECT_EQ(copiesOnA, 0) << "not on the exiled card owner's stack";

    Server_Card *copy = nullptr;
    for (Server_Card *onStack : zone(players[1], ZoneNames::STACK)->getCards()) {
        if (onStack->getName() == QStringLiteral("Test Cipher") && !onStack->isOfferedTrigger()) {
            copy = onStack;
        }
    }
    ASSERT_NE(copy, nullptr);
    const int lifeA = players[0]->getLifeTotal();
    const int lifeB = players[1]->getLifeTotal();
    ASSERT_EQ(resolveCmd(players[1], copy), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), lifeB + 3) << "the controller of the copy gains life";
    EXPECT_EQ(players[0]->getLifeTotal(), lifeA) << "the exiled card's owner does not";
}

TEST_F(CipherTest, AnUnencodedCreatureDealingDamageOffersNothing)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *other = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_TRUE(bear && other);
    put(players[0], QStringLiteral("Test Cipher"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Test Cipher"), ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    Server_Card *encode = offerOn(players[0]);
    ASSERT_NE(encode, nullptr);
    GameEventStorage encodeGes;
    ASSERT_EQ(resolve(players[0], encode, encodeGes), Response::RespOk);
    answerPrompt(players[0], 0); // yes, encode
    answerPrompt(players[0], 0); // the creature

    game->setActivePhase(5);
    Command_DeclareAttacker attack;
    attack.set_card_id(other->getId());
    attack.set_defender_player_id(players[1]->getPlayerId());
    attack.set_defender_card_id(-1);
    GameEventStorage attackGes;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, attackGes), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    GameEventStorage confirmGes;
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, confirmGes), Response::RespOk);
    game->setActivePhase(6);
    Command_ConfirmCombat blocks;
    blocks.set_step(Command_ConfirmCombat::BLOCKERS);
    GameEventStorage blockGes;
    ASSERT_EQ(players[1]->cmdConfirmCombat(blocks, rc, blockGes), Response::RespOk);
    Command_DealCombatDamage deal;
    GameEventStorage dealGes;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc, dealGes), Response::RespOk);
    dealGes.sendToGame(game);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(offerOn(players[0]), nullptr) << "only the encoded creature triggers the card";
}
