
SECTIONS
{
	.sg_telem :
	{
		__sg_telem_start = .;

		*(.sg_telem)

		__sg_telem_end = .;
	}
}
# INSERT AFTER .bss;

# -3 because of the header
ASSERT(__sg_telem_end - __sg_telem_start < 65534, ".sg_telem section cannot contain more than 65534 bytes.");
