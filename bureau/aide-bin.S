// L'aide de compression (aide/jpeg.c), rangee telle quelle dans le bureau.
	.section .rodata
	.global aide_debut
	.global aide_fin
aide_debut:
	.incbin "jpeg-aide"
aide_fin:
	.global lecteur_debut
	.global lecteur_fin
lecteur_debut:
	.incbin "lecteur-aide"
lecteur_fin:
	.section .note.GNU-stack,"",@progbits
