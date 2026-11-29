/**
 * @file        codegen/store_order_test.cpp
 * @brief       Shared stores next to an lwsync keep the 360's store order
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

#include <rex/codegen/codegen_context.h>
#include <rex/codegen/function_node.h>
#include <rex/codegen/test_support.h>

#include "codegen/codegen_flags.h"

using namespace rex::codegen;

namespace {

constexpr uint32_t kBase = 0x82000000;
constexpr uint32_t kBlr = 0x4E800020;
constexpr uint32_t kLwsync = 0x7C2004AC;
constexpr uint32_t kLwzR11 = 0x817E0370;      // lwz r11,880(r30)
constexpr uint32_t kStwFirst = 0x93EB0018;    // stw r31,24(r11)   BO2 effect list: first index
constexpr uint32_t kStwCount = 0x92EA0830;    // stw r23,2096(r10) BO2 effect list: reader count = 0
constexpr uint32_t kStwOffset = 0x92BC0000;   // stw r21,0(r28)    BO2 decompress job: read offset
constexpr uint32_t kStbBusy = 0x9ABD0000;     // stb r21,0(r29)    BO2 decompress job: busy = 0
constexpr uint32_t kStwStack = 0x90610008;    // stw r3,8(r1)

std::string Generate(std::initializer_list<uint32_t> words) {
  std::vector<uint8_t> data;
  for (uint32_t w : words) {
    data.insert(data.end(), {static_cast<uint8_t>(w >> 24), static_cast<uint8_t>(w >> 16),
                             static_cast<uint8_t>(w >> 8), static_cast<uint8_t>(w)});
  }
  TestModule module;
  module.Load(kBase, data.data(), data.size());
  RecompilerConfig config;
  config.projectName = "storeordertest";
  auto ctx = CodegenContext::Create(BinaryView::fromModule(module), std::move(config));
  ctx.analysisState().format = "xex";
  ctx.analysisState().loadAddress = kBase;
  ctx.analysisState().entryPoint = kBase;
  ctx.analysisState().imageSize = static_cast<uint32_t>(data.size());
  auto* fn = ctx.graph.addFunction(kBase, static_cast<uint32_t>(data.size()),
                                   FunctionAuthority::DISCOVERED, true);
  REQUIRE(fn != nullptr);
  fn->discover({{kBase, static_cast<uint32_t>(data.size())}}, {}, {});
  fn->seal();
  EmitContext emitCtx{ctx.binary(), ctx.Config(), ctx.graph, kBase, nullptr, nullptr};
  return fn->emitCpp(emitCtx);
}

constexpr const char* kFence = "std::atomic_thread_fence(std::memory_order_release);";

size_t Fences(const std::string& s) {
  size_t n = 0;
  for (size_t at = s.find(kFence); at != std::string::npos; at = s.find(kFence, at + 1))
    ++n;
  return n;
}

size_t At(const std::string& s, const char* t) {
  const size_t at = s.find(t);
  REQUIRE(at != std::string::npos);
  return at;
}

}  // namespace

TEST_CASE("Two shared stores after an lwsync get a fence between them", "[codegen][store-order]") {
  // BO2 sub_822F4650 at 0x822F4834: lwsync; first index; reader count (the release)
  const auto code = Generate({kLwsync, kLwzR11, kStwFirst, kStwCount, kBlr});
  REQUIRE(Fences(code) == 1);
  CHECK(At(code, "// stw r31,24(r11)") < At(code, kFence));
  CHECK(At(code, "// stw r23,2096(r10)") < At(code, kFence));  // fence sits right before the store's code
  CHECK(At(code, "REX_STORE_U32(ctx.r10.u32 + 2096") > At(code, kFence));
}

TEST_CASE("The last shared store before an lwsync gets a fence ahead of it", "[codegen][store-order]") {
  // BO2 sub_822ACDD8 at 0x822AD074: read offset; busy = 0 (the release); lwsync
  const auto code = Generate({kStwOffset, kStbBusy, kLwsync, kBlr});
  REQUIRE(Fences(code) == 1);
  CHECK(At(code, "// stw r21,0(r28)") < At(code, kFence));
  CHECK(At(code, "// stb r21,0(r29)") < At(code, kFence));
  CHECK(At(code, kFence) < At(code, "// lwsync"));
}

TEST_CASE("Stack stores do not count", "[codegen][store-order]") {
  CHECK(Fences(Generate({kLwsync, kStwStack, kLwzR11, kStwFirst, kBlr})) == 0);
  CHECK(Fences(Generate({kStwStack, kLwsync, kBlr})) == 0);
}

TEST_CASE("No barrier, no fence", "[codegen][store-order]") {
  CHECK(Fences(Generate({kLwzR11, kStwFirst, kStwCount, kBlr})) == 0);
}

TEST_CASE("The setting turns the fences off", "[codegen][store-order]") {
  REXCVAR_SET(store_order_fences, false);
  const auto code = Generate({kLwsync, kLwzR11, kStwFirst, kStwCount, kBlr});
  REXCVAR_SET(store_order_fences, true);
  CHECK(Fences(code) == 0);
}
