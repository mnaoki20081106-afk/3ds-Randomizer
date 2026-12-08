# PC でコアの処理をテストする: make -C tests
CXX ?= g++
CORE := ../Sources/core
SRC := $(CORE)/Inflate.cpp $(CORE)/Arc0.cpp $(CORE)/Arc0Walk.cpp $(CORE)/Level5Compress.cpp $(CORE)/Xpck.cpp $(CORE)/Yw2Randomizer.cpp $(CORE)/Yw2Tables.cpp $(CORE)/SaveSlot.cpp $(CORE)/Search.cpp $(CORE)/JpNames.cpp $(CORE)/CfgBin.cpp $(CORE)/Sjis.cpp $(CORE)/SjisTable.cpp $(CORE)/CfgDoc.cpp $(CORE)/YkwTables.cpp $(CORE)/Yw1Randomizer.cpp $(CORE)/Yw3Randomizer.cpp
FLAGS := -std=gnu++20 -O1 -Wall -Wextra -Wno-unused -fno-exceptions -fno-rtti -I$(CORE)
all:
	mkdir -p out
	$(CXX) $(FLAGS) cfgdoc_test.cpp $(SRC) -o out/cfgdoc_test
	out/cfgdoc_test
	$(CXX) $(FLAGS) stream_test.cpp $(SRC) -lz -o out/stream_test
	out/stream_test
	$(CXX) $(FLAGS) arc0_test.cpp $(SRC) -o out/arc0_test
	for m in none lz10 zlib huf8 huf4; do for l in normal dirsfirst badcrc dircrc0; do python3 make_arc0.py out/t_$$m.fa $$m $$l && out/arc0_test out/t_$$m.fa out/t_$$m.out.fa $$l || exit 1; done; done
	$(CXX) $(FLAGS) union_test.cpp $(SRC) -o out/union_test
	for m in none lz10 zlib huf8 huf4; do python3 make_union.py out/ub.fa out/uu.fa $$m && out/union_test out/ub.fa out/uu.fa out/uo.fa || exit 1; done
	$(CXX) $(FLAGS) yw2_test.cpp $(SRC) -o out/yw2_test
	python3 make_yw2.py out/base.fa out/update.fa
	out/yw2_test out/base.fa out/update.fa out/base.out.fa out/update.out.fa
	$(CXX) $(FLAGS) -I../Sources/jpkb jpime_test.cpp ../Sources/jpkb/JpIme.cpp -o out/jpime_test
	out/jpime_test ../dict/kanji-list.txt
	$(CXX) $(FLAGS) yw1_test.cpp $(SRC) -o out/yw1_test
	python3 make_yw1.py out/yw1.fa out/yw1u.fa && python3 make_yw1.py out/yw1bad.fa out/yw1u2.fa bad
	out/yw1_test out/yw1.fa out/yw1u.fa out/yw1bad.fa out/yw1.out.fa out/yw1u.out.fa
