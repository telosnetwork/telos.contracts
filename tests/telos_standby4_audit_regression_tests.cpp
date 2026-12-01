#include <boost/test/unit_test.hpp>

#include "eosio.system_tester.hpp"

using namespace eosio_system;

BOOST_AUTO_TEST_SUITE(telos_standby4_audit_regressions)

BOOST_FIXTURE_TEST_CASE(zero_vote_inactive_row_preserves_pay_bucket,
                        eosio_system_tester) try {
   const asset large_asset = core_sym::from_string("80.0000");

   std::vector<account_name> voted;
   for (uint8_t i = 0; i < 21; ++i) {
      voted.emplace_back(std::string("vprod") + toBase31(i));
   }

   const name inactive_zero = "aprodooooooo"_n;
   std::vector<account_name> active_zero;
   for (uint8_t i = 0; i < 4; ++i) {
      active_zero.emplace_back(std::string("zprod") + toBase31(i));
   }

   std::vector<account_name> all = voted;
   all.emplace_back(inactive_zero);
   all.insert(all.end(), active_zero.begin(), active_zero.end());
   setup_producer_accounts(all);
   for (const auto& producer : all) {
      BOOST_REQUIRE_EQUAL(success(), regproducer(producer));
   }
   BOOST_REQUIRE_EQUAL(success(),
      push_action(inactive_zero, "unregprod"_n, mvo()("producer", inactive_zero)));

   create_account_with_resources("auditvoter11"_n, config::system_account_name,
                                 core_sym::from_string("1.0000"), false,
                                 large_asset, large_asset);
   transfer(config::system_account_name, "auditvoter11"_n,
            core_sym::from_string("400000000.0000"), config::system_account_name);
   BOOST_REQUIRE_EQUAL(success(),
      stake("auditvoter11"_n, core_sym::from_string("150000000.0000"),
            core_sym::from_string("150000000.0000")));
   BOOST_REQUIRE_EQUAL(success(), vote("auditvoter11"_n, voted));

   produce_blocks();
   produce_blocks((1000 - get_global_state()["block_num"].as<uint32_t>()) + 1);
   produce_blocks(3598);

   const int64_t bpay_before = get_balance("eosio.bpay"_n).get_amount();
   produce_blocks();
   const int64_t funded = get_balance("eosio.bpay"_n).get_amount() - bpay_before;

   int64_t assigned = 0;
   uint32_t payment_rows = 0;
   for (const auto& producer : voted) {
      const auto payment = get_payment_info(producer);
      BOOST_REQUIRE(!payment.is_null());
      assigned += payment["pay"].as<asset>().get_amount();
      ++payment_rows;
   }
   for (const auto& producer : active_zero) {
      const auto payment = get_payment_info(producer);
      BOOST_REQUIRE(!payment.is_null());
      assigned += payment["pay"].as<asset>().get_amount();
      ++payment_rows;
   }

   BOOST_REQUIRE(get_payment_info(inactive_zero).is_null());
   BOOST_REQUIRE_EQUAL(payment_rows, 25u);
   BOOST_TEST_MESSAGE("funded=" << funded << " assigned=" << assigned
                      << " ratio=" << (double(assigned) / double(funded)));
   BOOST_TEST(assigned <= funded);
   BOOST_TEST(funded - assigned < 25);
} FC_LOG_AND_RETHROW()

BOOST_AUTO_TEST_SUITE_END()

#include <boost/test/unit_test.hpp>
#include <fc/crypto/bls_private_key.hpp>

#include "eosio.system_tester.hpp"

using namespace eosio_system;

struct standby4_finalizer_proof_tester : eosio_system_tester {
   static fc::crypto::blslib::bls_private_key new_bls_key() {
      return fc::crypto::blslib::bls_private_key::generate();
   }

   fc::variant get_finalizer_info(const account_name& account) {
      vector<char> data = get_row_by_account(config::system_account_name,
                                              config::system_account_name,
                                              "finalizers"_n, account);
      return data.empty() ? fc::variant() : abi_ser.binary_to_variant(
         "finalizer_info", data,
         abi_serializer::create_yield_function(abi_serializer_max_time));
   }

   fc::variant get_last_prop_finalizers() {
      vector<char> data = get_row_by_account(config::system_account_name,
                                              config::system_account_name,
                                              "lastpropfins"_n, account_name(0));
      return data.empty() ? fc::variant() : abi_ser.binary_to_variant(
         "last_prop_finalizers_info", data,
         abi_serializer::create_yield_function(abi_serializer_max_time));
   }

   action_result regfinkey(const account_name& finalizer,
                           const std::string& key,
                           const std::string& pop) {
      return push_action(finalizer, "regfinkey"_n, mvo()
         ("finalizer_name", finalizer)
         ("finalizer_key", key)
         ("proof_of_possession", pop));
   }

   action_result delfinkey(const account_name& finalizer,
                           const std::string& key) {
      return push_action(finalizer, "delfinkey"_n, mvo()
         ("finalizer_name", finalizer)
         ("finalizer_key", key));
   }

   action_result switchtosvnn() {
      return push_action(config::system_account_name, "switchtosvnn"_n, mvo());
   }
};

BOOST_AUTO_TEST_SUITE(telos_standby4_audit_regressions)

BOOST_FIXTURE_TEST_CASE(delfinkey_excludes_unpaid_replacement,
                        standby4_finalizer_proof_tester) try {
   const asset large_asset = core_sym::from_string("80.0000");
   create_account_with_resources("keyvoter2222"_n, config::system_account_name,
                                 core_sym::from_string("1.0000"), false,
                                 large_asset, large_asset);
   create_account_with_resources("keyvoter3333"_n, config::system_account_name,
                                 core_sym::from_string("1.0000"), false,
                                 large_asset, large_asset);

   std::vector<account_name> producers;
   for (uint8_t i = 0; i < 26; ++i) {
      producers.emplace_back(std::string("kprod") + toBase31(i));
   }
   setup_producer_accounts(producers);
   for (const auto& producer : producers) {
      BOOST_REQUIRE_EQUAL(success(), regproducer(producer));
   }

   transfer(config::system_account_name, "keyvoter2222"_n,
            core_sym::from_string("400000000.0000"), config::system_account_name);
   BOOST_REQUIRE_EQUAL(success(),
      stake("keyvoter2222"_n, core_sym::from_string("150000000.0000"),
            core_sym::from_string("150000000.0000")));
   BOOST_REQUIRE_EQUAL(success(), vote("keyvoter2222"_n,
      vector<name>(producers.begin(), producers.begin() + 25)));

   transfer(config::system_account_name, "keyvoter3333"_n,
            core_sym::from_string("2000000.0000"), config::system_account_name);
   BOOST_REQUIRE_EQUAL(success(),
      stake("keyvoter3333"_n, core_sym::from_string("500000.0000"),
            core_sym::from_string("500000.0000")));
   BOOST_REQUIRE_EQUAL(success(),
      vote("keyvoter3333"_n, vector<name>{producers.back()}));

   activate_network();
   produce_blocks(250);

   std::vector<std::string> public_keys;
   for (const auto& producer : producers) {
      const auto key = new_bls_key();
      public_keys.emplace_back(key.get_public_key().to_string());
      BOOST_REQUIRE_EQUAL(success(), regfinkey(
         producer, public_keys.back(), key.proof_of_possession().to_string()));
   }

   BOOST_REQUIRE_EQUAL(success(), switchtosvnn());
   produce_blocks(10);

   const auto policy_before = get_last_prop_finalizers();
   BOOST_REQUIRE_EQUAL(
      policy_before["last_proposed_finalizers"].get_array().size(), 21u);

   for (size_t i = 21; i < 25; ++i) {
      BOOST_REQUIRE_EQUAL(success(), delfinkey(producers[i], public_keys[i]));
   }

   name victim;
   size_t victim_index = 0;
   for (const auto& entry : policy_before["last_proposed_finalizers"].get_array()) {
      const name candidate(entry["fin_authority"]["description"].as_string());
      auto found = std::find(producers.begin(), producers.begin() + 21, candidate);
      if (found != producers.begin() + 21) {
         victim = candidate;
         victim_index = std::distance(producers.begin(), found);
         break;
      }
   }
   BOOST_REQUIRE(victim != name());

   BOOST_REQUIRE_EQUAL(wasm_assert_msg("deleting this finalizer key would drop the keyed producer set below the active schedule size; unregister the producer or register a replacement first"),
                       delfinkey(victim, public_keys[victim_index]));
   BOOST_REQUIRE(!get_finalizer_info(victim).is_null());

   // Unpaid rank 26 does not reduce the eligible pool when its key is retired.
   BOOST_REQUIRE_EQUAL(success(), delfinkey(producers.back(), public_keys.back()));

   // Restoring a paid standby supplies a real replacement and permits retirement.
   const auto replacement_key = new_bls_key();
   BOOST_REQUIRE_EQUAL(success(), regfinkey(producers[21],
      replacement_key.get_public_key().to_string(),
      replacement_key.proof_of_possession().to_string()));
   BOOST_REQUIRE_EQUAL(success(), delfinkey(victim, public_keys[victim_index]));
   BOOST_REQUIRE(get_finalizer_info(victim).is_null());

   produce_blocks(250);
   const auto policy_after = get_last_prop_finalizers();
   bool deleted_key_still_in_policy = false;
   for (const auto& entry : policy_after["last_proposed_finalizers"].get_array()) {
      deleted_key_still_in_policy |=
         entry["fin_authority"]["description"].as_string() == victim.to_string();
   }
   BOOST_TEST_MESSAGE("retired top-21 finalizer absent from replacement policy: "
                      << victim.to_string());
   BOOST_REQUIRE(!deleted_key_still_in_policy);
   BOOST_REQUIRE_EQUAL(policy_after["last_proposed_finalizers"].get_array().size(), 21u);
} FC_LOG_AND_RETHROW()

BOOST_AUTO_TEST_SUITE_END()
