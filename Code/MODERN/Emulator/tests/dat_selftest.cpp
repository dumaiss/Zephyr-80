// license:BSD-3-Clause
// copyright-holders:Kitamura
// TEST-ONLY: standalone self-test of the mapper header against the
// fixture written from the architecture tables (tests/dat_fixture.py).
#include "osdcomm.h"
using osd::u8;
using osd::u16;
using osd::u32;
using osd::u64;
#include "zephyr80_dat.h"
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>

namespace {

int fail(char const *what, unsigned detail)
{
	std::cerr << "FAIL " << what << ' ' << detail << '\n';
	return 1;
}

} // namespace

int main(int argc, char **argv)
{
	using namespace zephyr80_dat;
	if (argc != 2)
		return 2;
	std::ifstream fixture(argv[1]);
	std::string line;
	unsigned maps = 0;
	while (std::getline(fixture, line))
	{
		if (line.compare(0, 4, "MAP ") != 0)
			continue;
		std::istringstream row(line.substr(4));
		mapper m;
		unsigned value, control, logical, physical;
		std::string device;
		for (unsigned i = 0; i < ENTRIES; i++)
		{
			if (!(row >> std::hex >> value))
				return 2;
			m.write_entry(i, value);
		}
		if (!(row >> std::hex >> control >> logical >> device >> physical))
			return 2;
		m.write_control(control);
		auto const got = m.translate(logical);
		if (got.device != (device == "rom" ? region::ROM : device == "pma" ? region::PMA : region::SRAM) || got.address != physical || got.address >= 0x200000
			|| (got.address & PAGE_OFFSET_MASK) != (logical & PAGE_OFFSET_MASK))
		{
			std::cerr << "FAIL " << line << '\n';
			return 1;
		}
		++maps;
	}
	if (maps < 3000)
		return fail("map rows", maps);

	// Pass mode shows the first 64 KiB of ROM whatever the entries hold.
	mapper m;
	for (unsigned seed = 1; seed <= 4096; seed++)
	{
		m.control = DAT_BANK | MAP_ENABLE;
		m.reset(seed);
		if (m.control != 0 || m.mapped() || m.bank() != 0)
			return fail("reset control", seed);
		std::set<unsigned> pages;
		for (unsigned i = 0; i < ENTRIES; i++)
		{
			if (m.entry[i] > PAGE_MASK)
				return fail("reset entry range", seed);
			pages.insert(m.entry[i]);
		}
		if (pages.size() != ENTRIES || (pages.size() == 1 && *pages.begin() == 0))
			return fail("reset pattern", seed);
		for (unsigned la = 0; la < 0x10000; la += 0x111)
		{
			auto const got = m.translate(la);
			if (got.device != region::ROM || got.address != la)
				return fail("pass mode", seed);
		}
	}
	mapper a, b;
	a.reset(1);
	b.reset(2);
	if (std::equal(std::begin(a.entry), std::end(a.entry), std::begin(b.entry)))
		return fail("reset patterns differ", 0);

	// Eight page bits and two control bits, whatever the data byte holds.
	for (unsigned value = 0; value < 256; value++)
	{
		m.write_entry(3, value);
		m.write_control(value);
		if (m.entry[3] != value || m.control != (value & 3))
			return fail("write masks", value);
	}
	// Entry numbers wrap to the sixteen registers, ROM pages are below 40h.
	for (unsigned page = 0; page < 256; page++)
	{
		m.write_control(MAP_ENABLE);
		m.write_entry(15, page);
		m.write_control(MAP_ENABLE | DAT_BANK);
		auto const got = m.translate(0xffff);
		if (got.device != (page < 0x40 ? region::ROM : page < 0x80 ? region::PMA : region::SRAM) || got.address != ((page << 13) | 0x1fff))
			return fail("page", page);
	}
	std::cout << "PASS mapper self-test: " << maps << " fixture translations, 4096 reset patterns, pass mode, write masks, 256 pages\n";
}
