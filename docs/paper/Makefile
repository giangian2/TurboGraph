# Build the paper: make (needs latexmk and a TeX distribution)
main.pdf: main.tex refs.bib $(wildcard sections/*.tex)
	latexmk -pdf -interaction=nonstopmode main.tex

clean:
	latexmk -C

.PHONY: clean
