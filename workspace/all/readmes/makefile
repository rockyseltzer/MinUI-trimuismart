# readmes: wraps README.txt to the screen width (40 columns).

readmes:
ifneq ($(wildcard ../readmes/README-in.txt),)
	cd ../readmes && fmt -w 40 -s ./README-in.txt > ./README-out.txt
	cd ../readmes && rm ./README-in.txt
else
endif
