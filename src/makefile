# Makefile pour Systema Sentinela (SOFA + WASM Kernel)

CC = emcc
CXX = em++
SOFA_DIR = src
CFLAGS_C = -O3 -I $(SOFA_DIR)
CXXFLAGS = -O3 -Wall -Wextra -std=c++17 -I $(SOFA_DIR)
TARGET = ../wasm_astronomie.js

SRCS_C = $(wildcard $(SOFA_DIR)/*.c)
OBJS_C = $(SRCS_C:.c=.o)
SRCS_CPP = astro_engine.cpp

EXPORTS = "[\
'_creerContextePersistant',\
'_detruireContextePersistant',\
'_executerCalculOptime',\
'_calculerParametresSiderauxEtSolaires',\
'_calculerERA',\
'_chargerCoefficientsEGM',\
'_calculerOndulationGeoideEGM',\
'_tailleAstroInputParams',\
'_tailleAstroResult',\
'_offsetAstroResult',\
'_offsetAstroOutput',\
'_offsetGumUncertaintyBudget',\
'_malloc',\
'_free'\
]"

EXTRA_METHODS = "['ccall','cwrap','HEAPF64','HEAP32','getValue','setValue']"

all: $(TARGET)

$(SOFA_DIR)/%.o: $(SOFA_DIR)/%.c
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
