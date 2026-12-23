# Makefile pour Systema Sentinela (SOFA + WASM Kernel)

CC = emcc
CXX = em++
CFLAGS_C = -O3 -I src
CXXFLAGS = -O3 -Wall -Wextra -std=c++17 -I src
TARGET = ../wasm_astronomie.js

SRCS_C = $(filter-out src/t_sofa_c.c,$(wildcard src/*.c))
OBJS_C = $(SRCS_C:.c=.o)
SRCS_CPP = astro_engine.cpp

EXPORTS = "[\
'_creerContextePersistant',\
'_detruireContextePersistant',\
'_executerCalculOptime',\
'_calculerParametresSiderauxEtSolaires',\
'_chargerCoefficientsEGM',\
'_calculerOndulationGeoideEGM',\
'_calculerOndulationGeoid',\
'_tailleAstroInputParams',\
'_tailleAstroResult',\
'_offsetGumUncertaintyBudget',\
'_offsetAstroResult',\
'_malloc',\
'_free'\
]"

EXTRA_METHODS = "['ccall','cwrap','HEAPF64','HEAP32','getValue','setValue']"

all: $(TARGET)

src/%.o: src/%.c
	$(CC) $(CFLAGS_C) -c $< -o $@

$(TARGET): $(SRCS_CPP) $(OBJS_C)
	$(CXX) $(CXXFLAGS) $(SRCS_CPP) $(OBJS_C) \
		-s WASM=1 \
		-s FORCE_FILESYSTEM=1 \
		-s ALLOW_MEMORY_GROWTH=1 \
		-s INITIAL_MEMORY=33554432 \
		-s EXPORTED_FUNCTIONS=$(EXPORTS) \
		-s EXPORTED_RUNTIME_METHODS=$(EXTRA_METHODS) \
		-o $(TARGET)

clean:
	rm -f $(TARGET) ../wasm_astronomie.wasm $(OBJS_C)
