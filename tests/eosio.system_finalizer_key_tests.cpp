#include <boost/test/unit_test.hpp>
#include <eosio/chain/abi_serializer.hpp>
#include <fc/crypto/bls_private_key.hpp>
#include <fc/variant_object.hpp>

#include "eosio.system_tester.hpp"

/*
 * Tests for the Savanna finalizer key actions (regfinkey, actfinkey,
 * delfinkey) and the switchtosvnn consensus transition added in PR #59.
 *
 * NOTE: written against the Spring (TelosZero core) tester. These tests
 * were authored without a local Spring build available and need a CI run
 * to verify; they are modeled on AntelopeIO/reference-contracts
 * eosio.system finalizer key tests and the local Telos tester helpers.
 */

using namespace eosio_system;

struct finalizer_key_tester : eosio_system_tester {
   static fc::crypto::blslib::bls_private_key new_bls_key() {
      return fc::crypto::blslib::bls_private_key::generate();
   }

   fc::variant get_finalizer_info( const account_name& act ) {
      vector<char> data = get_row_by_account( config::system_account_name, config::system_account_name, "finalizers"_n, act );
      return data.empty() ? fc::variant() : abi_ser.binary_to_variant( "finalizer_info", data, abi_serializer::create_yield_function(abi_serializer_max_time) );
   }

   fc::variant get_last_prop_finalizers() {
      vector<char> data = get_row_by_account( config::system_account_name, config::system_account_name, "lastpropfins"_n, account_name(0) );
      return data.empty() ? fc::variant() : abi_ser.binary_to_variant( "last_prop_finalizers_info", data, abi_serializer::create_yield_function(abi_serializer_max_time) );
   }

   action_result regfinkey( const account_name& finalizer, const std::string& key, const std::string& pop ) {
      return push_action( finalizer, "regfinkey"_n, mvo()
                          ("finalizer_name", finalizer)
                          ("finalizer_key", key)
                          ("proof_of_possession", pop) );
   }

   action_result actfinkey( const account_name& finalizer, const std::string& key ) {
      return push_action( finalizer, "actfinkey"_n, mvo()
                          ("finalizer_name", finalizer)
                          ("finalizer_key", key) );
   }

   action_result delfinkey( const account_name& finalizer, const std::string& key ) {
      return push_action( finalizer, "delfinkey"_n, mvo()
                          ("finalizer_name", finalizer)
                          ("finalizer_key", key) );
   }

   action_result switchtosvnn( const account_name& signer ) {
      return push_action( signer, "switchtosvnn"_n, mvo() );
   }
};

BOOST_AUTO_TEST_SUITE(eosio_system_finalizer_key_tests)

BOOST_FIXTURE_TEST_CASE( regfinkey_validation, finalizer_key_tester ) try {
   const account_name alice = "alice1111111"_n;
   const account_name prod  = "defproducer1"_n;

   create_account_with_resources( prod, config::system_account_name, core_sym::from_string("10.0000"), false );
   transfer( config::system_account_name, prod, core_sym::from_string("1000.0000"), config::system_account_name );
   BOOST_REQUIRE_EQUAL( success(), stake( prod, prod, core_sym::from_string("100.0000"), core_sym::from_string("100.0000") ) );
   BOOST_REQUIRE_EQUAL( success(), regproducer( prod ) );

   const auto key = new_bls_key();
   const std::string pubkey = key.get_public_key().to_string();
   const std::string pop    = key.proof_of_possession().to_string();

   // not a registered producer
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "finalizer alice1111111 is not a registered producer" ),
                        regfinkey( alice, pubkey, pop ) );

   // malformed key / pop prefixes
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "finalizer key does not start with PUB_BLS: UNKNOWN_" + pubkey.substr(8) ),
                        regfinkey( prod, "UNKNOWN_" + pubkey.substr(8), pop ) );
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "proof of possession signature does not start with SIG_BLS: UNKNOWN_" + pop.substr(8) ),
                        regfinkey( prod, pubkey, "UNKNOWN_" + pop.substr(8) ) );

   // proof of possession must match the key
   const auto other = new_bls_key();
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "proof of possession check failed" ),
                        regfinkey( prod, pubkey, other.proof_of_possession().to_string() ) );

   // success
   BOOST_REQUIRE_EQUAL( success(), regfinkey( prod, pubkey, pop ) );
   auto fin = get_finalizer_info( prod );
   BOOST_REQUIRE_EQUAL( fin["finalizer_name"].as_string(), prod.to_string() );
   BOOST_REQUIRE_EQUAL( fin["finalizer_key_count"].as<uint32_t>(), 1u );

   // duplicate key rejected
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "duplicate finalizer key: " + pubkey ),
                        regfinkey( prod, pubkey, pop ) );
} FC_LOG_AND_RETHROW()

BOOST_FIXTURE_TEST_CASE( finalizer_key_lifecycle, finalizer_key_tester ) try {
   const account_name prod = "defproducer1"_n;

   create_account_with_resources( prod, config::system_account_name, core_sym::from_string("10.0000"), false );
   transfer( config::system_account_name, prod, core_sym::from_string("1000.0000"), config::system_account_name );
   BOOST_REQUIRE_EQUAL( success(), stake( prod, prod, core_sym::from_string("100.0000"), core_sym::from_string("100.0000") ) );
   BOOST_REQUIRE_EQUAL( success(), regproducer( prod ) );

   const auto key1 = new_bls_key();
   const auto key2 = new_bls_key();
   const std::string pub1 = key1.get_public_key().to_string();
   const std::string pub2 = key2.get_public_key().to_string();

   BOOST_REQUIRE_EQUAL( success(), regfinkey( prod, pub1, key1.proof_of_possession().to_string() ) );
   BOOST_REQUIRE_EQUAL( success(), regfinkey( prod, pub2, key2.proof_of_possession().to_string() ) );
   BOOST_REQUIRE_EQUAL( get_finalizer_info( prod )["finalizer_key_count"].as<uint32_t>(), 2u );

   // first registered key is the active one; activating it again fails
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "finalizer key was already active: " + pub1 ),
                        actfinkey( prod, pub1 ) );

   // unregistered key cannot be activated
   const auto key3 = new_bls_key();
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "finalizer key was not registered: " + key3.get_public_key().to_string() ),
                        actfinkey( prod, key3.get_public_key().to_string() ) );

   // switch active key to key2
   BOOST_REQUIRE_EQUAL( success(), actfinkey( prod, pub2 ) );

   // an active key cannot be deleted while other keys remain
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "cannot delete an active key unless it is the last registered finalizer key, has 2 keys" ),
                        delfinkey( prod, pub2 ) );

   // delete the non-active key, then the last (active) key
   BOOST_REQUIRE_EQUAL( success(), delfinkey( prod, pub1 ) );
   BOOST_REQUIRE_EQUAL( get_finalizer_info( prod )["finalizer_key_count"].as<uint32_t>(), 1u );
   BOOST_REQUIRE_EQUAL( success(), delfinkey( prod, pub2 ) );
   BOOST_REQUIRE( get_finalizer_info( prod ).is_null() );
} FC_LOG_AND_RETHROW()

BOOST_FIXTURE_TEST_CASE( switchtosvnn_guards_and_transition, finalizer_key_tester ) try {
   // requires the system account's authority
   BOOST_REQUIRE_EQUAL( error( "missing authority of eosio" ),
                        switchtosvnn( "alice1111111"_n ) );

   // establish an active 21-producer schedule
   auto producer_names = active_and_vote_producers();

   // every scheduled producer must have an active finalizer key
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "producer " + producer_names[0].to_string() + " does not have an active finalizer key" ),
                        switchtosvnn( config::system_account_name ) );

   // register a finalizer key for each scheduled producer
   for( const auto& p : producer_names ) {
      const auto key = new_bls_key();
      BOOST_REQUIRE_EQUAL( success(),
                           regfinkey( p, key.get_public_key().to_string(), key.proof_of_possession().to_string() ) );
   }

   BOOST_REQUIRE_EQUAL( success(), switchtosvnn( config::system_account_name ) );

   // first finalizer policy stored, one finalizer per scheduled producer
   auto lpf = get_last_prop_finalizers();
   BOOST_REQUIRE( !lpf.is_null() );
   BOOST_REQUIRE_EQUAL( lpf["last_proposed_finalizers"].get_array().size(), producer_names.size() );

   // transition proceeds
   produce_blocks( 10 );

   // one-way switch
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "switchtosvnn can be run only once" ),
                        switchtosvnn( config::system_account_name ) );
} FC_LOG_AND_RETHROW()

// Regression for the Savanna autokick fix: once on Savanna,
// set_proposed_producers() succeeds even when the schedule is unchanged.
// Schedule metrics (and their in-flight missed-block counters) must survive
// those no-op proposals instead of being rebuilt every scheduling round.
BOOST_FIXTURE_TEST_CASE( savanna_schedule_metrics_preserved, finalizer_key_tester ) try {
   auto producer_names = active_and_vote_producers();

   for( const auto& p : producer_names ) {
      const auto key = new_bls_key();
      BOOST_REQUIRE_EQUAL( success(),
                           regfinkey( p, key.get_public_key().to_string(), key.proof_of_possession().to_string() ) );
   }
   BOOST_REQUIRE_EQUAL( success(), switchtosvnn( config::system_account_name ) );
   produce_blocks( 10 );

   auto get_metrics = [&]() {
      vector<char> data = get_row_by_account( config::system_account_name, config::system_account_name,
                                              "schedulemetr"_n, "schedulemetr"_n );
      BOOST_REQUIRE( !data.empty() );
      return abi_ser.binary_to_variant( "schedule_metrics_state", data, abi_serializer::create_yield_function(abi_serializer_max_time) );
   };

   auto before = get_metrics();
   const auto before_metrics = before["producers_metric"].get_array();
   BOOST_REQUIRE_EQUAL( before_metrics.size(), producer_names.size() );

   // cross several update_elected_producers() rounds (one per ~120 slots)
   // with unchanged membership
   produce_blocks( 500 );

   auto after = get_metrics();
   const auto after_metrics = after["producers_metric"].get_array();

   // membership must be unchanged - the metrics vector must not have been
   // rebuilt (a rebuild resets every producer's counters to 12, which was
   // the bug that disabled autokick under Savanna)
   BOOST_REQUIRE_EQUAL( after_metrics.size(), before_metrics.size() );

   // at least one producer should be mid-cycle (counter != 12) at any given
   // instant while blocks are being produced; if every single counter reads
   // exactly 12 the metrics were just wiped
   bool any_mid_cycle = false;
   for( const auto& m : after_metrics ) {
      if( m["missed_blocks_per_cycle"].as<uint32_t>() != 12 ) {
         any_mid_cycle = true;
         break;
      }
   }
   BOOST_REQUIRE( any_mid_cycle );
} FC_LOG_AND_RETHROW()

// Regression for audit finding #9: under Savanna an active scheduled producer must not be able
// to delete its last finalizer key. Doing so removes it from the keyed set and can push the keyed
// producer count below last_producer_schedule_size, freezing both producer-schedule and
// finalizer-policy updates. The producer must unregister first.
BOOST_FIXTURE_TEST_CASE( delfinkey_blocked_for_active_producer_under_savanna, finalizer_key_tester ) try {
   auto producer_names = active_and_vote_producers();
   const auto victim = producer_names[0];

   std::string victim_pub;
   for( const auto& p : producer_names ) {
      const auto key = new_bls_key();
      const auto pub = key.get_public_key().to_string();
      if( p == victim ) victim_pub = pub;
      BOOST_REQUIRE_EQUAL( success(),
                           regfinkey( p, pub, key.proof_of_possession().to_string() ) );
   }
   BOOST_REQUIRE_EQUAL( success(), switchtosvnn( config::system_account_name ) );

   // With exactly last_producer_schedule_size (21) keyed producers, dropping one would leave too
   // few keyed candidates to fill the schedule, so the deletion is blocked (no replacement).
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "deleting this finalizer key would drop the keyed producer set below the active schedule size; unregister the producer or register a replacement first" ),
                        delfinkey( victim, victim_pub ) );

   // once the producer is unregistered (inactive), the key may be deleted
   BOOST_REQUIRE_EQUAL( success(), push_action( victim, "unregprod"_n, mvo()("producer", victim) ) );
   BOOST_REQUIRE_EQUAL( success(), delfinkey( victim, victim_pub ) );
} FC_LOG_AND_RETHROW()

BOOST_FIXTURE_TEST_CASE( keyless_paid_standby_does_not_admit_unpaid_rank26, finalizer_key_tester ) try {
   const asset large_asset = core_sym::from_string("80.0000");
   create_account_with_resources("keyvoter2222"_n, config::system_account_name,
                                 core_sym::from_string("1.0000"), false, large_asset, large_asset);
   create_account_with_resources("keyvoter3333"_n, config::system_account_name,
                                 core_sym::from_string("1.0000"), false, large_asset, large_asset);
   std::vector<account_name> producers;
   for (uint8_t i = 0; i < 26; ++i) producers.emplace_back(std::string("kprod") + toBase31(i));
   setup_producer_accounts(producers);
   for (const auto& producer : producers) BOOST_REQUIRE_EQUAL(success(), regproducer(producer));
   transfer(config::system_account_name, "keyvoter2222"_n,
            core_sym::from_string("400000000.0000"), config::system_account_name);
   BOOST_REQUIRE_EQUAL(success(), stake("keyvoter2222"_n, core_sym::from_string("150000000.0000"), core_sym::from_string("150000000.0000")));
   BOOST_REQUIRE_EQUAL(success(), vote("keyvoter2222"_n, vector<name>(producers.begin(), producers.begin()+25)));
   transfer(config::system_account_name, "keyvoter3333"_n,
            core_sym::from_string("2000000.0000"), config::system_account_name);
   BOOST_REQUIRE_EQUAL(success(), stake("keyvoter3333"_n, core_sym::from_string("500000.0000"), core_sym::from_string("500000.0000")));
   BOOST_REQUIRE_EQUAL(success(), vote("keyvoter3333"_n, vector<name>{producers.back()}));
   activate_network();
   produce_blocks(250);
   for (size_t i=0; i<producers.size(); ++i) {
      if (i==24) continue; // Paid rank25 has no finalizer key; rank26 does.
      const auto key=new_bls_key();
      BOOST_REQUIRE_EQUAL(success(), regfinkey(producers[i], key.get_public_key().to_string(), key.proof_of_possession().to_string()));
   }
   BOOST_REQUIRE_EQUAL(success(), switchtosvnn(config::system_account_name));
   produce_blocks(10);
   for (int cycle=0; cycle<6; ++cycle) {
      produce_block(fc::hours(13));
      produce_blocks(250);
      const auto rotation=get_rotation_state();
      BOOST_REQUIRE_NE(producers.back(), rotation["sbp_currently_in"].as<name>());
      const auto policy=get_last_prop_finalizers();
      for (const auto& fin : policy["last_proposed_finalizers"].get_array()) {
         BOOST_REQUIRE_NE(producers.back().to_string(), fin["fin_authority"]["description"].as_string());
      }
   }
} FC_LOG_AND_RETHROW()


BOOST_FIXTURE_TEST_CASE( keyed_shortage_still_closes_missed_block_window, finalizer_key_tester ) try {
   const auto scheduled = active_and_vote_producers();
   for( const auto& p : scheduled ) {
      const auto key = new_bls_key();
      BOOST_REQUIRE_EQUAL( success(),
                           regfinkey( p, key.get_public_key().to_string(), key.proof_of_possession().to_string() ) );
   }
   BOOST_REQUIRE_EQUAL( success(), switchtosvnn( config::system_account_name ) );
   produce_blocks( 250 );

   // Five new, keyless producers take paid ranks in the raw top25. The
   // existing 21-seat schedule remains active, but only 20 candidates can
   // enter a new Savanna schedule. No unpaid rank may fill the shortage.
   std::vector<account_name> keyless = {
      "keylessproda"_n, "keylessprodb"_n, "keylessprodc"_n,
      "keylessprodd"_n, "keylessprode"_n
   };
   setup_producer_accounts( keyless, core_sym::from_string("1000.0000") );
   for( const auto& p : keyless ) {
      BOOST_REQUIRE_EQUAL( success(), buyrambytes( config::system_account_name, p, 16 * 1024 ) );
      BOOST_REQUIRE_EQUAL( success(), regproducer( p ) );
   }

   std::vector<account_name> voted( scheduled.begin(), scheduled.begin() + 20 );
   voted.insert( voted.end(), keyless.begin(), keyless.end() );
   BOOST_REQUIRE_EQUAL( success(), vote( "alice1111111"_n, voted ) );
   produce_blocks( 250 );

   const auto metrics = get_gmetrics_state()["producers_metric"].get_array();
   BOOST_REQUIRE_EQUAL( metrics.size(), scheduled.size() );
   const name victim = metrics.front()["bp_name"].as<name>();
   uint32_t missed = 0;
   for( uint32_t i = 0; i < 5000 && missed == 0; ++i ) {
      if( control->pending_block_producer() == victim ) produce_block( fc::milliseconds( 500 * 12 ) );
      else produce_block();
      if( i % 100 == 0 ) missed = get_producer_info(victim)["missed_blocks_per_rotation"].as<uint32_t>();
   }
   BOOST_REQUIRE_GT( missed, 0u );
   BOOST_REQUIRE_LT( missed, 648u );
   const uint32_t lifetime_before = get_producer_info(victim)["lifetime_missed_blocks"].as<uint32_t>();

   const auto before = get_rotation_state();
   const auto before_rotation_time = before["last_rotation_time"].as_string();
   produce_block( fc::hours( 13 ) );
   const auto after = get_rotation_state();
   const auto victim_after = get_producer_info(victim);

   // Schedule proposals remain blocked by the keyed shortage, while the
   // accounting boundary still advances and flushes the missed-block count.
   BOOST_REQUIRE_NE( before_rotation_time, after["last_rotation_time"].as_string() );
   BOOST_REQUIRE_EQUAL( true, victim_after["is_active"].as<bool>() );
   BOOST_REQUIRE_EQUAL( 0u, victim_after["times_kicked"].as<uint32_t>() );
   BOOST_REQUIRE_EQUAL( 0u, victim_after["missed_blocks_per_rotation"].as<uint32_t>() );
   BOOST_REQUIRE_GE( victim_after["lifetime_missed_blocks"].as<uint32_t>(), lifetime_before + missed );
   const auto policy = get_last_prop_finalizers();
   BOOST_REQUIRE_EQUAL( policy["last_proposed_finalizers"].get_array().size(), scheduled.size() );
} FC_LOG_AND_RETHROW()


BOOST_FIXTURE_TEST_CASE( keyed_shortage_retries_next_standby_without_second_reset, finalizer_key_tester ) try {
   const auto scheduled = active_and_vote_producers();
   std::vector<account_name> standbys = {
      "spareproda"_n, "spareprodb"_n, "spareprodc"_n, "spareprodd"_n
   };
   setup_producer_accounts( standbys, core_sym::from_string("1000.0000") );
   for( const auto& p : standbys ) {
      BOOST_REQUIRE_EQUAL( success(), buyrambytes( config::system_account_name, p, 16 * 1024 ) );
      BOOST_REQUIRE_EQUAL( success(), regproducer(p) );
   }
   std::vector<account_name> paid( scheduled.begin(), scheduled.end() );
   paid.insert( paid.end(), standbys.begin(), standbys.end() );
   BOOST_REQUIRE_EQUAL( success(), vote( "alice1111111"_n, paid ) );
   produce_blocks( 250 );

   for( const auto& p : paid ) {
      const auto key = new_bls_key();
      BOOST_REQUIRE_EQUAL( success(),
                           regfinkey( p, key.get_public_key().to_string(), key.proof_of_possession().to_string() ) );
   }
   BOOST_REQUIRE_EQUAL( success(), switchtosvnn( config::system_account_name ) );
   produce_blocks( 250 );
   produce_block( fc::hours( 13 ) );
   produce_blocks( 250 );
   const auto saved = get_rotation_state();
   const uint32_t old_standby_index = saved["sbp_in_index"].as<uint32_t>();
   BOOST_REQUIRE_GE( old_standby_index, 21u );
   BOOST_REQUIRE_LE( old_standby_index, 24u );

   std::vector<account_name> keyless = {
      "keylessproda"_n, "keylessprodb"_n, "keylessprodc"_n,
      "keylessprodd"_n, "keylessprode"_n
   };
   setup_producer_accounts( keyless, core_sym::from_string("1000.0000") );
   for( const auto& p : keyless ) {
      BOOST_REQUIRE_EQUAL( success(), buyrambytes( config::system_account_name, p, 16 * 1024 ) );
      BOOST_REQUIRE_EQUAL( success(), regproducer(p) );
   }
   std::vector<account_name> shortage_vote( scheduled.begin(), scheduled.begin() + 20 );
   shortage_vote.insert( shortage_vote.end(), keyless.begin(), keyless.end() );
   BOOST_REQUIRE_EQUAL( success(), vote( "alice1111111"_n, shortage_vote ) );
   produce_blocks( 250 );
   produce_block( fc::hours( 13 ) );
   const auto shortage = get_rotation_state();
   BOOST_REQUIRE_EQUAL( old_standby_index, shortage["sbp_in_index"].as<uint32_t>() );
   BOOST_REQUIRE_NE( 0u, shortage["bp_out_index"].as<uint32_t>() & (uint32_t(1) << 31) );

   // Restore the original 25 keyed candidates before the new 12-hour
   // accounting window expires. The postponed pair advances immediately,
   // preserving the old standby cursor without closing that window twice.
   BOOST_REQUIRE_EQUAL( success(), vote( "alice1111111"_n, paid ) );
   produce_blocks( 250 );
   const auto recovered = get_rotation_state();
   const uint32_t expected_index = old_standby_index == 24 ? 21 : old_standby_index + 1;
   BOOST_REQUIRE_EQUAL( expected_index, recovered["sbp_in_index"].as<uint32_t>() );
   BOOST_REQUIRE_EQUAL( 0u, recovered["bp_out_index"].as<uint32_t>() & (uint32_t(1) << 31) );
   BOOST_REQUIRE_EQUAL( shortage["last_rotation_time"].as_string(),
                        recovered["last_rotation_time"].as_string() );
   BOOST_REQUIRE_EQUAL( standbys[expected_index - 21], recovered["sbp_currently_in"].as<name>() );
   const auto policy = get_last_prop_finalizers();
   bool found_next_standby = false;
   for( const auto& fin : policy["last_proposed_finalizers"].get_array() ) {
      if( fin["fin_authority"]["description"].as_string() == standbys[expected_index - 21].to_string() ) {
         found_next_standby = true;
      }
   }
   BOOST_REQUIRE( found_next_standby );
} FC_LOG_AND_RETHROW()

BOOST_AUTO_TEST_SUITE_END()
