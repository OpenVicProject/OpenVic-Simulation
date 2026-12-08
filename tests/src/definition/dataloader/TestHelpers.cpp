#include "TestHelpers.hpp"

#include <filesystem>

#include <openvic-dataloader/v2script/AbstractSyntaxTree.hpp>

#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticBag.hpp"

#include "Helper.hpp"
#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;
using namespace OpenVic::dataloader::test;
using namespace std::string_view_literals;

TEST_CASE("parser fixture loads a VDF snippet and cleans up on destruction") {
	std::filesystem::path path;

	{
		TestParser parser { "example_key = example_value\n"
							"nested = {\n"
							"\tinner_key = inner_value\n"
							"}\n" };

		REQUIRE(parser.parsed());
		REQUIRE(parser.root() != nullptr);
		CHECK(parser.root()->kind() == ovdl::v2script::ast::NodeKind::FileTree);
		CHECK(parser.bag().parser() == parser.parser());
		CHECK(static_cast<bool>(parser.parser()->find_intern("example_key")));

		path = parser.path();
	}

	CHECK_FALSE(std::filesystem::exists(path));
}

TEST_CASE("ast fixture builds hand-built dryad nodes") {
	TestAst ast;

	auto* assign = ast.create_assign("some_key", "some_value");
	REQUIRE(assign != nullptr);
	CHECK(assign->kind() == ovdl::v2script::ast::NodeKind::AssignStatement);
	CHECK(assign->left() != nullptr);
	CHECK(assign->left()->kind() == ovdl::v2script::ast::NodeKind::IdentifierValue);
	CHECK(assign->right() != nullptr);

	// Each statement can only live in one container: dryad asserts on re-insertion.
	auto* list = ast.create_list({ ast.create_assign("list_key", "list_value") });
	CHECK(list->kind() == ovdl::v2script::ast::NodeKind::ListValue);

	auto* root = ast.create_file_tree({ ast.create_assign("root_key", "root_value") });
	REQUIRE(root != nullptr);
	CHECK(root->kind() == ovdl::v2script::ast::NodeKind::FileTree);

	auto* string_value = ast.create_string("quoted");
	CHECK(string_value->value().view() == "quoted"sv);
}
