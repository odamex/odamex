#include <string>

#include "gtest/gtest.h"

#include "oupdate_verify.h"

namespace
{

std::string SHA256Of(const std::string& input)
{
	OSHA256Context ctx;
	ctx.update(input.data(), input.length());
	return ctx.final().getHexStr();
}

} // namespace

TEST(SHA256, EmptyString)
{
	EXPECT_EQ(SHA256Of(""),
	          "E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855");
}

TEST(SHA256, Abc)
{
	EXPECT_EQ(SHA256Of("abc"),
	          "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD");
}

TEST(SHA256, TwoBlockMessage)
{
	EXPECT_EQ(SHA256Of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
	          "248D6A61D20638B8E5C026930C3E6039A33CE45964FF2167F6ECEDD419DB06C1");
}

TEST(SHA256, MillionA)
{
	// Fed in uneven chunks so the buffering path across block boundaries is
	// exercised, not just whole blocks.
	OSHA256Context ctx;
	const std::string chunk(1000, 'a');
	for (int i = 0; i < 1000; i++)
		ctx.update(chunk.data(), chunk.length());

	EXPECT_EQ(ctx.final().getHexStr(),
	          "CDC76E5C9914FB9281A1C7E284D73E67F1809A48A497200E046D39CCC7112CD0");
}

TEST(SHA256, ByteAtATimeMatchesBulk)
{
	const std::string input = "The quick brown fox jumps over the lazy dog";

	OSHA256Context byByte;
	for (const char ch : input)
		byByte.update(&ch, 1);

	EXPECT_EQ(byByte.final().getHexStr(), SHA256Of(input));
}

TEST(SHA256, ContextIsReusableAfterReset)
{
	OSHA256Context ctx;
	ctx.update("abc", 3);
	(void)ctx.final();

	ctx.reset();
	ctx.update("abc", 3);
	EXPECT_EQ(ctx.final().getHexStr(),
	          "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD");
}

TEST(SHA256, HashFromHexStr)
{
	OSHA256Hash hash;
	EXPECT_TRUE(OSHA256Hash::makeFromHexStr(
	    hash, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
	EXPECT_EQ(hash.getHexStr(),
	          "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD");
	EXPECT_FALSE(hash.empty());

	OSHA256Context ctx;
	ctx.update("abc", 3);
	EXPECT_TRUE(ctx.final() == hash);
}

TEST(SHA256, HashRejectsBadHexStr)
{
	OSHA256Hash hash;

	// Too short.
	EXPECT_FALSE(OSHA256Hash::makeFromHexStr(hash, "ba7816bf"));
	// Too long.
	EXPECT_FALSE(OSHA256Hash::makeFromHexStr(
	    hash, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad0"));
	// Right length, not hex.
	EXPECT_FALSE(OSHA256Hash::makeFromHexStr(
	    hash, "ga7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
	// Empty.
	EXPECT_FALSE(OSHA256Hash::makeFromHexStr(hash, ""));

	EXPECT_TRUE(hash.empty());
}

TEST(SHA256, SignatureVerificationFailsClosed)
{
	// TODO: Revisit this once I get something to verify Ed25519 signatures.
	std::string error;
	EXPECT_FALSE(OUpdate_VerifySignature("{}", "untrusted comment\nsignature", error));
	EXPECT_FALSE(error.empty());
}
